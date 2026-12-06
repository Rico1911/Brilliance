/* sidecar.cpp -- the external vision encoder (see sidecar.h). Windows: CreateProcessW with the
 * command file as stdin and a log file as stdout/stderr, so no shell quoting is involved. */
#include "mm/sidecar.h"

#include "rad_internal.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace rad {
namespace mm {

namespace {

struct Cfg {
    std::string exe, mmproj;
    int64_t max_tokens = 16384;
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

#if defined(_WIN32)
std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
#endif

const char* extension_of(const std::vector<uint8_t>& b) {
    if (b.size() > 8 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G') return ".png";
    if (b.size() > 3 && b[0] == 0xFF && b[1] == 0xD8) return ".jpg";
    if (b.size() > 2 && b[0] == 'B' && b[1] == 'M') return ".bmp";
    if (b.size() > 4 && b[0] == 'R' && b[1] == 'I' && b[2] == 'F' && b[3] == 'F') return ".webp";
    if (b.size() > 4 && b[0] == 'G' && b[1] == 'I' && b[2] == 'F') return ".gif";
    return ".img";
}

int run_worker(const std::string& img_path, const std::string& sve_path, const std::string& dir,
               int64_t max_tokens, std::string* why) {
#if defined(_WIN32)
    const std::string cmd_path = dir + "\\enc.txt";
    const std::string log_path = dir + "\\worker.log";
    {
        FILE* f = std::fopen(cmd_path.c_str(), "wb");
        if (!f) { *why = "cannot write the command file"; return RAD_E_IO; }
        std::fprintf(f, "ENC %s %s\nQUIT\n", img_path.c_str(), sve_path.c_str());
        std::fclose(f);
    }
    SECURITY_ATTRIBUTES sa{ sizeof sa, nullptr, TRUE };
    HANDLE hin = CreateFileW(widen(cmd_path).c_str(), GENERIC_READ, FILE_SHARE_READ, &sa,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE hout = CreateFileW(widen(log_path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hin == INVALID_HANDLE_VALUE || hout == INVALID_HANDLE_VALUE) {
        if (hin != INVALID_HANDLE_VALUE) CloseHandle(hin);
        if (hout != INVALID_HANDLE_VALUE) CloseHandle(hout);
        *why = "cannot open the worker's stdin/stdout files";
        return RAD_E_IO;
    }
    std::wstring cmd = L"\"" + widen(cfg().exe) + L"\" --mmproj \"" + widen(cfg().mmproj) +
                       L"\" --model x" + (cfg().gpu ? L" --gpu" : L"") + L" --max-tokens " +
                       std::to_wstring((long long)max_tokens);
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = hin;
    si.hStdOutput = hout;
    si.hStdError = hout;
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(hin);
    CloseHandle(hout);
    if (!started) {
        *why = "CreateProcessW failed for the sidecar";
        return RAD_E_IO;
    }
    const DWORD waited = WaitForSingleObject(pi.hProcess, (DWORD)cfg().timeout_s * 1000u);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (waited != WAIT_OBJECT_0) {
        *why = "the sidecar timed out";
        return RAD_E_CANCELLED;
    }
    if (code != 0) {
        *why = "the sidecar exited with " + std::to_string((long long)code);
        return RAD_E_STATE;
    }
    return RAD_OK;
#else
    (void)img_path; (void)sve_path; (void)dir;
    *why = "the external vision encoder is Windows-only in this checkout";
    return RAD_E_UNSUPPORTED;
#endif
}

}  // namespace

bool vision_sidecar_enabled() { return cfg().ok; }

int64_t vision_sidecar_max_tokens() { return cfg().max_tokens; }

std::string vision_sidecar_status() {
    const Cfg& c = cfg();
    if (!c.ok) return "external vision encoder off (" + c.why + ")";
    return "external vision encoder: " + c.exe + " with " + c.mmproj + ", up to " +
           std::to_string((long long)c.max_tokens) + " image tokens" + (c.gpu ? " on the GPU" : " on the CPU");
}

int vision_sidecar_encode(const std::vector<uint8_t>& img, int64_t n_embd, int64_t max_tokens,
                          std::vector<uint16_t>* rows, int32_t* gh, int32_t* gw,
                          std::string* why) {
    const Cfg& c = cfg();
    if (!c.ok) { *why = c.why; return RAD_E_UNSUPPORTED; }
    if (img.empty()) { *why = "the item carries no image bytes"; return RAD_E_INVAL; }

#if defined(_WIN32)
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
    const int rc = run_worker(img_path, sve_path, base, max_tokens, why);
    if (rc != RAD_OK) {
        std::remove(img_path.c_str());
        return rc;
    }
    FILE* f = std::fopen(sve_path.c_str(), "rb");
    if (!f) { *why = "the worker wrote no .sve"; std::remove(img_path.c_str()); return RAD_E_IO; }
    char magic[8] = {};
    int32_t h = 0, w = 0, dim = 0;
    const bool head_ok = std::fread(magic, 1, 8, f) == 8 && std::memcmp(magic, "SVE1", 4) == 0 &&
                         std::fread(&h, 4, 1, f) == 1 && std::fread(&w, 4, 1, f) == 1 &&
                         std::fread(&dim, 4, 1, f) == 1;
    if (!head_ok || h <= 0 || w <= 0 || dim <= 0 || (int64_t)dim != n_embd) {
        std::fclose(f);
        std::remove(img_path.c_str());
        *why = "the .sve header does not fit (h/w/dim " + std::to_string(h) + "/" +
               std::to_string(w) + "/" + std::to_string(dim) + ", want dim " +
               std::to_string((long long)n_embd) + ")";
        return RAD_E_FORMAT;
    }
    const int64_t n = (int64_t)h * (int64_t)w;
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
    *gh = h;
    *gw = w;
    return RAD_OK;
#else
    *why = "the external vision encoder is Windows-only in this checkout";
    return RAD_E_UNSUPPORTED;
#endif
}

}  /* namespace mm */
}  /* namespace rad */
