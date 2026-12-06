/* sidecar.cpp -- the external vision encoder (see sidecar.h).
 *
 * Windows: one worker process kept alive for the engine's lifetime (start + warmup once), spoken to
 * through two pipes: `ENC <image> <out.sve>` in, one `OK|ERR ...` line out. The image is the
 * request's own bytes written to the temp directory; the worker writes the SVE1 result there.
 * A worker that died or that misses its deadline is restarted on the next picture; a restart that
 * fails is reported to the caller (the engine decides what to do with the request).
 */
#include "mm/sidecar.h"
#include "mm/vision_cache.h"

#include "rad_internal.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace rad {
namespace mm {

namespace {

/* Set by vision_sidecar_abort(): a shutdown must not wait out an encode's whole deadline (the
 * worker may be in a multi-second pass). read_line checks it on every poll and fails the encode,
 * so the pump's thread joins promptly and the destructor does not hang. */
std::atomic<bool> g_abort{false};
std::atomic<uint64_t> g_generation{0};
/* The worker and its in/out files are process-wide. Serialize the entire
 * transaction (including cache lookup/publication and SVE parsing), not just
 * pipe I/O. Otherwise a second engine can replace out.sve or restart the
 * worker between a successful ENC and cache publication. Abort stays atomic. */
std::mutex g_transaction_mu;

struct Cfg {
    std::string exe, mmproj;
    int64_t max_tokens = 16384;   /* a hint for the report; the encode passes the caller's limit */
    int     gpu = 1;
    int     timeout_s = 600;
    bool    ok = false;
    std::string why;
};

const Cfg& cfg() {
    static const Cfg c = [] {
        Cfg x;
        const char* e = std::getenv("BRILLIANCE_VISION_SIDECAR");
        const char* m = std::getenv("BRILLIANCE_VISION_MMPROJ");
        if (!e || !*e || !m || !*m) {
            x.why = "BRILLIANCE_VISION_SIDECAR / BRILLIANCE_VISION_MMPROJ not set";
            return x;
        }
        x.exe = e;
        x.mmproj = m;
        FILE* f = std::fopen(x.exe.c_str(), "rb");
        if (!f) { x.why = "the sidecar executable does not open"; return x; }
        std::fclose(f);
        f = std::fopen(x.mmproj.c_str(), "rb");
        if (!f) { x.why = "the mmproj does not open"; return x; }
        std::fclose(f);
        if (const char* t = std::getenv("BRILLIANCE_VISION_MAX_TOKENS")) {
            const long v = std::strtol(t, nullptr, 10);
            if (v >= 64) x.max_tokens = v;
        }
        if (const char* g = std::getenv("BRILLIANCE_VISION_GPU")) x.gpu = (g[0] == '0' && !g[1]) ? 0 : 1;
        if (const char* s = std::getenv("BRILLIANCE_VISION_TIMEOUT_S")) {
            const long v = std::strtol(s, nullptr, 10);
            if (v > 0) x.timeout_s = (int)v;
        }
        x.ok = true;
        return x;
    }();
    return c;
}

uint16_t f32_to_bf16(float f) {
    uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    const uint32_t lsb = (u >> 16) & 1u;
    u += 0x7fffu + lsb;
    return (uint16_t)(u >> 16);
}

const char* extension_of(const std::vector<uint8_t>& b) {
    if (b.size() > 8 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G') return ".png";
    if (b.size() > 3 && b[0] == 0xFF && b[1] == 0xD8) return ".jpg";
    if (b.size() > 2 && b[0] == 'B' && b[1] == 'M') return ".bmp";
    if (b.size() > 4 && b[0] == 'R' && b[1] == 'I' && b[2] == 'F' && b[3] == 'F') return ".webp";
    if (b.size() > 4 && b[0] == 'G' && b[1] == 'I' && b[2] == 'F') return ".gif";
    return ".img";
}

#if defined(_WIN32)
std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

/* The persistent worker: one process, two pipes, one lock. Every call restarts it if it is not
 * running (a crash, a timeout) so a dead worker costs one picture, not the server. */
struct Worker {
    std::mutex mu;
    HANDLE in_w = nullptr;    /* parent writes the commands here */
    HANDLE out_r = nullptr;   /* parent reads the answers here */
    HANDLE proc = nullptr;
    std::string pending;      /* bytes read but not yet a line */
    bool started = false;
    uint64_t serial = 0;          /* guarded by mu; zero is never a READY generation */
    int64_t running_tokens = 0;   /* the --max-tokens this process was started with */
    std::string why;

    ~Worker() { stop(); }

    void stop() {
        g_generation.store(0, std::memory_order_release);
        if (in_w) {
            DWORD wrote = 0;
            (void)WriteFile(in_w, "QUIT\n", 5, &wrote, nullptr);
        }
        if (proc) {
            if (WaitForSingleObject(proc, 5000) != WAIT_OBJECT_0) TerminateProcess(proc, 0);
            CloseHandle(proc);
            proc = nullptr;
        }
        if (in_w) { CloseHandle(in_w); in_w = nullptr; }
        if (out_r) { CloseHandle(out_r); out_r = nullptr; }
        pending.clear();
        started = false;
    }

    bool start(int64_t max_tokens) {
        stop();
        SECURITY_ATTRIBUTES sa{ sizeof sa, nullptr, TRUE };
        HANDLE in_r = nullptr, out_w = nullptr;
        if (!CreatePipe(&in_r, &in_w, &sa, 1 << 16) || !CreatePipe(&out_r, &out_w, &sa, 1 << 16)) {
            why = "CreatePipe failed";
            stop();
            return false;
        }
        /* The child inherits its ends; the parent's copies of those must not. */
        SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
        std::wstring cmd = L"\"" + widen(cfg().exe) + L"\" --mmproj \"" + widen(cfg().mmproj) +
                           L"\" --model x" + (cfg().gpu ? L" --gpu" : L"") + L" --max-tokens " +
                           std::to_wstring((long long)(max_tokens > 0 ? max_tokens : cfg().max_tokens));
        std::vector<wchar_t> mut(cmd.begin(), cmd.end());
        mut.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = in_r;
        si.hStdOutput = out_w;
        si.hStdError = out_w;
        PROCESS_INFORMATION pi{};
        const BOOL okp = CreateProcessW(nullptr, mut.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        CloseHandle(in_r);
        CloseHandle(out_w);
        if (!okp) {
            why = "CreateProcessW failed for the sidecar";
            stop();
            return false;
        }
        CloseHandle(pi.hThread);
        proc = pi.hProcess;
        /* The reader prints `READY <dim> <tower>` once the tower is loaded and warmed up; anything
         * before it is its own banner (it names the tower and the device), which is not an error. */
        std::string line;
        bool ready = false;
        for (int i = 0; i < 64 && !ready; ++i) {
            if (!read_line(&line, 120000)) {
                why = "the sidecar did not become ready: " + why;
                stop();
                return false;
            }
            ready = line.compare(0, 5, "READY") == 0;
        }
        if (!ready) {
            why = "the sidecar never printed READY";
            stop();
            return false;
        }
        g_generation.store(++serial, std::memory_order_release);
        started = true;
        running_tokens = max_tokens > 0 ? max_tokens : cfg().max_tokens;
        g_abort.store(false, std::memory_order_release);
        return true;
    }

    /* One line from the worker, waiting up to `timeout_ms`; a dead worker reads as a failure. */
    bool read_line(std::string* out, int timeout_ms) {
        const DWORD deadline = GetTickCount() + (DWORD)timeout_ms;
        for (;;) {
            if (g_abort.load(std::memory_order_acquire)) { why = "aborted at shutdown"; return false; }
            const size_t nl = pending.find('\n');
            if (nl != std::string::npos) {
                *out = pending.substr(0, nl);
                if (!out->empty() && (*out)[out->size() - 1] == '\r') out->pop_back();
                pending.erase(0, nl + 1);
                return true;
            }
            DWORD avail = 0;
            if (!PeekNamedPipe(out_r, nullptr, 0, nullptr, &avail, nullptr)) {
                why = "the sidecar's output pipe closed";
                return false;
            }
            if (avail == 0) {
                if (GetTickCount() > deadline) { why = "the sidecar timed out"; return false; }
                Sleep(1);
                continue;
            }
            char buf[4096];
            DWORD got = 0;
            if (!ReadFile(out_r, buf, (DWORD)std::min<size_t>(sizeof buf, avail), &got, nullptr) || !got) {
                why = "the sidecar's output could not be read";
                return false;
            }
            pending.append(buf, got);
        }
    }

    uint64_t live_generation() {
        std::lock_guard<std::mutex> lk(mu);
        if (started && (!proc || WaitForSingleObject(proc, 0) != WAIT_TIMEOUT))
            stop();
        return g_generation.load(std::memory_order_acquire);
    }

    /* Sends one ENC and waits for its OK; restarts the worker once if it was not running. */
    int encode(const std::string& img, const std::string& sve, int64_t max_tokens, std::string* err) {
        std::lock_guard<std::mutex> lk(mu);
        if (started && max_tokens > 0 && running_tokens != max_tokens) stop();
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!started && !start(max_tokens)) { *err = why; continue; }
            std::string cmd = "ENC " + img + " " + sve + "\n";
            DWORD wrote = 0;
            if (!WriteFile(in_w, cmd.data(), (DWORD)cmd.size(), &wrote, nullptr) || wrote != cmd.size()) {
                why = "the sidecar's input pipe closed";
                stop();
                continue;
            }
            std::string line;
            if (!read_line(&line, cfg().timeout_s * 1000)) {
                *err = why;
                stop();
                continue;
            }
            if (line.compare(0, 2, "OK") == 0) return RAD_OK;
            /* An ERR line is the worker's own refusal of this picture: do not restart it. */
            *err = "the sidecar refused the picture: " + line;
            return RAD_E_FORMAT;
        }
        *err = why;
        return RAD_E_IO;
    }
};

Worker& worker() {
    static Worker w;
    return w;
}

}  // namespace

bool vision_sidecar_enabled() { return cfg().ok; }

void vision_sidecar_abort() { g_abort.store(true, std::memory_order_release); }
uint64_t vision_sidecar_generation() { return g_generation.load(std::memory_order_acquire); }

int64_t vision_sidecar_max_tokens() { return cfg().max_tokens; }

std::string vision_sidecar_status() {
    const Cfg& c = cfg();
    if (!c.ok) return "external vision encoder off (" + c.why + ")";
    return "external vision encoder: " + c.exe + " with " + c.mmproj + ", up to " +
           std::to_string((long long)c.max_tokens) + " image tokens" + (c.gpu ? " on the GPU" : " on the CPU");
}

static int vision_sidecar_encode_locked(const std::vector<uint8_t>& img, int64_t n_embd, int64_t max_tokens,
                          std::vector<uint16_t>* rows, int32_t* gh, int32_t* gw,
                          std::string* why) {
    const Cfg& c = cfg();
    if (!c.ok) { *why = c.why; return RAD_E_UNSUPPORTED; }
    if (img.empty()) { *why = "the item carries no image bytes"; return RAD_E_INVAL; }

    wchar_t tmp[MAX_PATH];
    DWORD tmpn = GetTempPathW(MAX_PATH, tmp);
    if (tmpn == 0 || tmpn >= MAX_PATH) { *why = "no temp directory"; return RAD_E_IO; }
    std::wstring dirw(tmp);
    dirw += L"radiance-vis-" + std::to_wstring((long long)GetCurrentProcessId());
    CreateDirectoryW(dirw.c_str(), nullptr);
    char dir[1024];
    const int dn = WideCharToMultiByte(CP_UTF8, 0, dirw.c_str(), -1, dir, sizeof dir, nullptr, nullptr);
    if (dn <= 0) { *why = "temp path too long"; return RAD_E_IO; }
    const std::string base = std::string(dir, (size_t)dn - 1);
    const std::string img_path = base + "\\in" + extension_of(img);
    const std::string sve_path = base + "\\out.sve";
    {
        FILE* f = std::fopen(img_path.c_str(), "wb");
        if (!f) { *why = "cannot write the image to the temp directory"; return RAD_E_IO; }
        const size_t wrote = std::fwrite(img.data(), 1, img.size(), f);
        std::fclose(f);
        if (wrote != img.size()) { *why = "short write of the image"; return RAD_E_IO; }
    }
    std::remove(sve_path.c_str());
    const int rc = worker().encode(img_path, sve_path, max_tokens, why);
    if (rc != RAD_OK) { std::remove(img_path.c_str()); return rc; }
    FILE* f = std::fopen(sve_path.c_str(), "rb");
    if (!f) { *why = "the worker wrote no .sve"; std::remove(img_path.c_str()); return RAD_E_IO; }
    /* The record is int32 {0x31455653 'SVE1', n_tokens, nx, ny, n_embd} then float32 rows, row i
     * at x = i % nx, y = i / nx. nx is the column count, ny the row count: the engine's item is
     * rows_h x rows_w, so nx -> gw and ny -> gh. (Reading the pair as h/w was invisible on square
     * pictures and transposed every other one; V9, 1024x768, caught it.) */
    int32_t magic = 0, n_tok = 0, nx = 0, ny = 0, dim = 0;
    const bool head_ok = std::fread(&magic, 4, 1, f) == 1 && magic == 0x31455653 &&
                         std::fread(&n_tok, 4, 1, f) == 1 && std::fread(&nx, 4, 1, f) == 1 &&
                         std::fread(&ny, 4, 1, f) == 1 && std::fread(&dim, 4, 1, f) == 1;
    if (!head_ok || nx <= 0 || ny <= 0 || dim <= 0 || n_tok <= 0 ||
        (int64_t)n_tok != (int64_t)nx * ny || (int64_t)dim != n_embd ||
        (max_tokens > 0 && n_tok > max_tokens) ||
        (uint64_t)dim > (std::numeric_limits<size_t>::max)() / sizeof(float) / (uint64_t)n_tok) {
        std::fclose(f);
        std::remove(img_path.c_str());
        std::remove(sve_path.c_str());
        *why = "the .sve header does not fit (n/nx/ny/dim " + std::to_string(n_tok) + "/" +
               std::to_string(nx) + "/" + std::to_string(ny) + "/" + std::to_string(dim) +
               ", want dim " + std::to_string((long long)n_embd) + ")";
        return RAD_E_FORMAT;
    }
    const int64_t n = (int64_t)n_tok;
    std::vector<float> tmp_rows((size_t)(n * n_embd));
    const size_t got = std::fread(tmp_rows.data(), sizeof(float), tmp_rows.size(), f);
    std::fclose(f);
    std::remove(img_path.c_str());
    std::remove(sve_path.c_str());
    if (got != tmp_rows.size()) {
        *why = "the .sve body is short (" + std::to_string((long long)got) + " of " +
               std::to_string((long long)tmp_rows.size()) + " floats)";
        return RAD_E_FORMAT;
    }
    rows->resize((size_t)(n * n_embd));
    for (size_t i = 0; i < tmp_rows.size(); ++i) (*rows)[i] = f32_to_bf16(tmp_rows[i]);
    *gh = ny;
    *gw = nx;
    return RAD_OK;
}

#else  /* not Windows */

bool vision_sidecar_enabled() { return false; }
void vision_sidecar_abort() {}
uint64_t vision_sidecar_generation() { return 0; }
int64_t vision_sidecar_max_tokens() { return 0; }
std::string vision_sidecar_status() { return "external vision encoder off (Windows only)"; }
static int vision_sidecar_encode_locked(const std::vector<uint8_t>&, int64_t, int64_t, std::vector<uint16_t>*,
                          int32_t*, int32_t*, std::string* why) {
    *why = "the external vision encoder is Windows-only in this checkout";
    return RAD_E_UNSUPPORTED;
}

#endif

// Caller holds g_transaction_mu. Check liveness before reusing a generation.
static uint64_t live_generation_locked() {
#if defined(_WIN32)
    return worker().live_generation();
#else
    return 0;
#endif
}

int vision_sidecar_encode(const std::vector<uint8_t>& img, int64_t n_embd, int64_t max_tokens,
                          std::vector<uint16_t>* rows, int32_t* gh, int32_t* gw,
                          std::string* why) {
    std::lock_guard<std::mutex> lk(g_transaction_mu);
    return vision_sidecar_encode_locked(img, n_embd, max_tokens, rows, gh, gw, why);
}

int vision_sidecar_cached_encode(VisionCache& cache, const VisionCacheKey& key,
                                 const std::vector<uint8_t>& img, std::vector<uint16_t>* rows,
                                 bool* hit, std::string* why) {
    std::lock_guard<std::mutex> lk(g_transaction_mu);
    cache.generation(live_generation_locked());
    *hit = cache.get(key, img, rows);
    if (*hit) return RAD_OK;
    int32_t gh = 0, gw = 0;
    const int rc = vision_sidecar_encode_locked(img, key.dim, key.cap, rows, &gh, &gw, why);
    // Actual generation that answered ENC, including a first start or retry.
    // No other caller can restart the worker or reuse its files in this scope.
    const uint64_t encoded_epoch = vision_sidecar_generation();
    const uint64_t live_epoch = live_generation_locked();
    cache.generation(live_epoch);
    if (rc != RAD_OK) return rc;
    if (gh != key.h || gw != key.w || !key.valid_rows(rows->size())) {
        *why = "the external vision encoder's grid or row count does not match this picture";
        return RAD_E_FORMAT;
    }
    if (encoded_epoch != 0 && encoded_epoch == live_epoch)
        (void)cache.put(key, img, *rows);
    return RAD_OK;
}

}  /* namespace mm */
}  /* namespace rad */
