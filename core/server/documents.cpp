#include "documents.h"
#include "oai_priv.h"
#include "rad_internal.h"
#include "mm/media.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string_view>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <cerrno>
#endif

namespace rad {
namespace server {

namespace {

uint32_t get_u32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

#if defined(_WIN32)
std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

bool is_file(const std::string& p) {
    const DWORD a = GetFileAttributesW(widen(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* rad-pdf.exe beside the running executable, or "" when there is none. */
std::string reader_beside_exe() {
    std::wstring buf(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
    if (n == 0 || n >= buf.size()) return "";
    buf.resize(n);
    const size_t slash = buf.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return "";
    const std::string p = narrow(buf.substr(0, slash + 1)) + "rad-pdf.exe";
    return is_file(p) ? p : "";
}

/* Closes what it holds. */
struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    explicit Handle(HANDLE x) : h(x == INVALID_HANDLE_VALUE ? nullptr : x) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { reset(); }
    void reset() { if (h) CloseHandle(h); h = nullptr; }
};

/* A command line argument quoted as CommandLineToArgvW reads it back. */
std::wstring quote_arg(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring q = L"\"";
    size_t bs = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { ++bs; continue; }
        if (c == L'"') q.append(bs * 2 + 1, L'\\');
        else q.append(bs, L'\\');
        bs = 0;
        q.push_back(c);
    }
    q.append(bs * 2, L'\\');
    q.push_back(L'"');
    return q;
}

/* The reader's token: the server's own, restricted, lowered.
 *  - Every privilege but change-notify is gone (DISABLE_MAX_PRIVILEGE).
 *  - Restricting SID RESTRICTED (S-1-5-12): an access is granted only if the object grants it
 *    too. System objects grant it to restricted code and the install grants it read+execute on
 *    rad-pdf.exe; the user's files do not, so the reader cannot read them (low integrity alone
 *    stops only writes). The system DLLs it imports are KnownDLLs, mapped from sections, not
 *    opened as files. (An app-package SID cannot restrict a token, and an AppContainer needs a
 *    registered profile, a registry write; neither is used.)
 *  - Low integrity: it can write nothing of the user's.
 *  - A default DACL that grants RESTRICTED as well, so the reader can open what it makes itself.
 * A restricted copy of the caller's own token needs no privilege to use. */
bool reader_token(Handle* out, std::string* why) {
    HANDLE self = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(),
                          TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT,
                          &self)) {
        *why = "OpenProcessToken failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    Handle s(self);
    struct LocalSid {
        PSID p = nullptr;
        ~LocalSid() { if (p) LocalFree(p); }
    } restricted_sid, system_sid, low;
    if (!ConvertStringSidToSidW(L"S-1-5-12", &restricted_sid.p) ||
        !ConvertStringSidToSidW(L"S-1-5-18", &system_sid.p) ||
        !ConvertStringSidToSidW(L"S-1-16-4096", &low.p)) {   // RESTRICTED, SYSTEM, Mandatory Label\Low
        *why = "the reader's SIDs could not be made (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    SID_AND_ATTRIBUTES restrict_to[1] = { { restricted_sid.p, 0 } };
    HANDLE restricted = nullptr;
    if (!CreateRestrictedToken(self, DISABLE_MAX_PRIVILEGE, 0, nullptr, 0, nullptr, 1, restrict_to,
                               &restricted)) {
        *why = "CreateRestrictedToken failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    Handle r(restricted);
    TOKEN_MANDATORY_LABEL tml{};
    tml.Label.Attributes = SE_GROUP_INTEGRITY;
    tml.Label.Sid = low.p;
    if (!SetTokenInformation(restricted, TokenIntegrityLevel, &tml,
                             sizeof tml + GetLengthSid(low.p))) {
        *why = "the reader's token could not be lowered (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    DWORD n = 0;
    GetTokenInformation(self, TokenUser, nullptr, 0, &n);
    std::vector<uint8_t> tu(n);
    if (!GetTokenInformation(self, TokenUser, tu.data(), n, &n)) {
        *why = "the server's user could not be read (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    const DWORD acl_size = sizeof(ACL) + 3 * (sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE);
    std::vector<uint8_t> acl_buf(acl_size);
    ACL* acl = (ACL*)acl_buf.data();
    TOKEN_DEFAULT_DACL dd{ acl };
    if (!InitializeAcl(acl, acl_size, ACL_REVISION) ||
        !AddAccessAllowedAce(acl, ACL_REVISION, GENERIC_ALL, ((TOKEN_USER*)tu.data())->User.Sid) ||
        !AddAccessAllowedAce(acl, ACL_REVISION, GENERIC_ALL, system_sid.p) ||
        !AddAccessAllowedAce(acl, ACL_REVISION, GENERIC_ALL, restricted_sid.p) ||
        !SetTokenInformation(restricted, TokenDefaultDacl, &dd, sizeof dd)) {
        *why = "the reader's default DACL could not be set (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    out->h = r.h;
    r.h = nullptr;
    return true;
}

/* A job that holds the reader: one process, `mem_mib` of committed memory, `cpu_s` of user CPU,
 * no UI, killed when the job handle closes (on every path out of run, the server's exit
 * included). */
bool reader_job(int64_t mem_mib, int32_t cpu_s, Handle* out, std::string* why) {
    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!job.h) { *why = "CreateJobObject failed (" + std::to_string(GetLastError()) + ")"; return false; }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
                                          JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION |
                                          JOB_OBJECT_LIMIT_ACTIVE_PROCESS |
                                          JOB_OBJECT_LIMIT_PROCESS_TIME;
    li.BasicLimitInformation.ActiveProcessLimit = 1;
    li.BasicLimitInformation.PerProcessUserTimeLimit.QuadPart = (LONGLONG)std::max(1, cpu_s) * 10000000LL;
    if (mem_mib > 0) {
        li.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        li.ProcessMemoryLimit = (SIZE_T)mem_mib << 20;
    }
    if (!SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &li, sizeof li)) {
        *why = "the reader's job limits could not be set (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    JOBOBJECT_BASIC_UI_RESTRICTIONS ui{};
    ui.UIRestrictionsClass = JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS |
                             JOB_OBJECT_UILIMIT_EXITWINDOWS | JOB_OBJECT_UILIMIT_GLOBALATOMS |
                             JOB_OBJECT_UILIMIT_HANDLES | JOB_OBJECT_UILIMIT_READCLIPBOARD |
                             JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS | JOB_OBJECT_UILIMIT_WRITECLIPBOARD;
    SetInformationJobObject(job.h, JobObjectBasicUIRestrictions, &ui, sizeof ui);
    out->h = job.h;
    job.h = nullptr;
    return true;
}
#else
/* rad-pdf beside the running executable, or "" when there is none. */
std::string reader_beside_exe() {
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return "";
    buf[n] = 0;
    std::string dir(buf);
    const size_t slash = dir.rfind('/');
    if (slash == std::string::npos) return "";
    const std::string p = dir.substr(0, slash) + "/rad-pdf";
    return access(p.c_str(), X_OK) == 0 ? p : "";
}

struct Fd {
    int fd = -1;
    ~Fd() { if (fd >= 0) close(fd); }
    void reset() { if (fd >= 0) close(fd); fd = -1; }
};
#endif

/* The media type a data: URL declares, "" for none or bare base64. */
std::string data_url_type(const std::string& s) {
    if (s.rfind("data:", 0) != 0) return "";
    const size_t end = s.find_first_of(";,", 5);
    return end == std::string::npos ? "" : s.substr(5, end - 5);
}

/* Text from a file can't be allowed to spell the server's media marker: in a request with media
 * the marker stands for a picture (tokenize_with_media). A document's own text never means it. */
std::string without_marker(std::string s) {
    const std::string m = RAD_MEDIA_MARKER;
    for (size_t at; (at = s.find(m)) != std::string::npos;) s.erase(at, m.size());
    return s;
}

json text_part(std::string t) { return json{ { "type", "text" }, { "text", std::move(t) } }; }

/* The reader's arguments, the same on every platform. */
std::vector<std::string> reader_args(const DocOptions& o, int64_t page_pixels, int64_t max_pages) {
    std::vector<std::string> args = { "--max-pages", std::to_string(max_pages),
                                      "--max-mem-mib", std::to_string(o.reader_mem_mib),
                                      "--max-cpu-s", std::to_string(std::max(1, o.timeout_s)) };
    if (page_pixels > 0) {
        for (const std::string& s : { std::string("--page-pixels"), std::to_string(page_pixels),
                                      std::string("--step"), std::to_string(o.step),
                                      std::string("--min-pixels"), std::to_string(o.min_pixels),
                                      std::string("--max-pixels"), std::to_string(o.max_pixels) })
            args.push_back(s);
    }
    if (o.text_order == DocOptions::TextOrder::Layout) {
        args.push_back("--text-order");
        args.push_back("layout");
    }
    return args;
}

/* The reader's exit, as the request's error. `code` is its exit code, `err_text` its stderr. */
int reader_outcome(int code, const std::string& err_text_in, const DocPageStream& ps,
                   const DocPages* out, const DocOptions& o, DocError* e, int64_t* n_pages,
                   std::string* why) {
    std::string err_text = err_text_in;
    while (!err_text.empty() && (err_text.back() == '\n' || err_text.back() == '\r'))
        err_text.pop_back();
    switch (code) {
    case 0:
        if (!ps.head || out->size() != ps.n) {
            *e = DocError::Internal;
            *why = "the PDF reader ended after " + std::to_string(out->size()) + " pages of " +
                   std::to_string(ps.n);
            return RAD_E_IO;
        }
        return RAD_OK;
    case 2: *e = DocError::Password; *why = "the PDF is password-protected"; return RAD_E_INVAL;
    case 3:
        *e = DocError::Security;
        *why = "the PDF is encrypted with a scheme this server does not read";
        return RAD_E_INVAL;
    case 4:
        *e = DocError::Format;
        *why = "the file could not be read as a PDF: " +
               (err_text.rfind("format ", 0) == 0 ? err_text.substr(7) : err_text);
        return RAD_E_INVAL;
    case 5:
        *e = DocError::TooManyPages;
        *n_pages = std::atoll(err_text.rfind("pages ", 0) == 0 ? err_text.c_str() + 6 : "0");
        *why = err_text;
        return RAD_E_INVAL;
    case 6:
        *e = DocError::Page;
        *why = "the PDF's " + (err_text.rfind("page ", 0) == 0 ? err_text : "page: " + err_text);
        return RAD_E_INVAL;
    default:
        (void)o;
        *e = code == 1 && err_text.find("no memory") != std::string::npos ? DocError::Crashed
                                                                          : DocError::Internal;
        *why = "the PDF reader failed (exit " + std::to_string(code) + "): " + err_text;
        return *e == DocError::Crashed ? RAD_E_INVAL : RAD_E_IO;
    }
}

}  // namespace

bool DocPageStream::take() {
    for (;;) {
        const size_t have = buf.size() - off;
        const uint8_t* p = buf.data() + off;
        if (!head) {
            if (have < 12) break;
            if (std::memcmp(p, "RADPDF1\n", 8) != 0) { why = "bad header"; return false; }
            n = get_u32(p + 8);
            off += 12;
            head = true;
            continue;
        }
        if (out->size() >= n) {
            if (have > 0) { why = "bytes after the last page"; return false; }
            break;
        }
        if (have < 4) break;
        const uint32_t tlen = get_u32(p);
        if (tlen > (64u << 20)) { why = "a page's text is over 64 MiB"; return false; }
        if (have < 4 + (size_t)tlen + 8) break;
        const uint32_t w = get_u32(p + 4 + tlen), h = get_u32(p + 8 + tlen);
        if ((w == 0) != (h == 0) || (page_pixels == 0 && w != 0) ||
            (uint64_t)w * h > (uint64_t)std::max<int64_t>(page_pixels, 0) * 4 + 4096) {
            why = "a page picture of " + std::to_string(w) + "x" + std::to_string(h);
            return false;
        }
        const size_t px = (size_t)w * h * 3;
        if (have < 4 + (size_t)tlen + 8 + px) break;
        DocPage pg;
        pg.text.assign((const char*)p + 4, tlen);
        pg.w = (int32_t)w;
        pg.h = (int32_t)h;
        if (w > 0) {
            std::string ew;
            if (mm::encode_image(p + 12 + tlen, (int32_t)w, (int32_t)h, 3, "png", 0, &pg.png,
                                 &ew) != RAD_OK) {
                why = "page " + std::to_string(out->size() + 1) + ": " + ew;
                return false;
            }
        }
        out->push_back(std::move(pg));
        off += 12 + tlen + px;
    }
    if (off > (1u << 20) && off * 2 > buf.size()) {
        buf.erase(buf.begin(), buf.begin() + (ptrdiff_t)off);
        off = 0;
    }
    return true;
}

bool looks_like_pdf(const std::vector<uint8_t>& b) {
    const size_t lim = std::min<size_t>(b.size(), 1024 + 5);
    for (size_t i = 0; i + 5 <= lim; ++i)
        if (std::memcmp(b.data() + i, "%PDF-", 5) == 0) return true;
    return false;
}

DocReader::DocReader(DocOptions o) : o_(std::move(o)) {
#if defined(_WIN32)
    if (!o_.reader.empty()) path_ = is_file(o_.reader) ? o_.reader : "";
#else
    if (!o_.reader.empty()) path_ = access(o_.reader.c_str(), X_OK) == 0 ? o_.reader : "";
#endif
    else path_ = reader_beside_exe();
}

int64_t DocReader::runs() const { std::lock_guard<std::mutex> l(mu_); return runs_; }
int64_t DocReader::hits() const { std::lock_guard<std::mutex> l(mu_); return hits_; }

int DocReader::read(const std::vector<uint8_t>& pdf, int64_t page_pixels, int64_t max_pages,
                    std::shared_ptr<const DocPages>* out, DocError* e, int64_t* n_pages,
                    std::string* why) {
    *e = DocError::None;
    const size_t h = std::hash<std::string_view>{}(
        std::string_view((const char*)pdf.data(), pdf.size()));
    {
        std::lock_guard<std::mutex> l(mu_);
        for (auto it = lru_.begin(); it != lru_.end(); ++it) {
            if (it->hash != h || it->page_pixels != page_pixels || it->pdf != pdf) continue;
            lru_.splice(lru_.begin(), lru_, it);
            ++hits_;
            if ((int64_t)it->pages->size() > max_pages) {
                *e = DocError::TooManyPages;
                *n_pages = (int64_t)it->pages->size();
                return RAD_E_INVAL;
            }
            *out = it->pages;
            return RAD_OK;
        }
        ++runs_;
    }
    auto pages = std::make_shared<DocPages>();
    const int rc = run(pdf, page_pixels, max_pages, pages.get(), e, n_pages, why);
    if (rc != RAD_OK) return rc;
    *out = pages;

    size_t bytes = pdf.size() + sizeof(Entry);
    for (const DocPage& p : *pages) bytes += p.text.size() + p.png.size() + sizeof(DocPage);
    if (o_.cache_bytes <= 0 || bytes > (size_t)o_.cache_bytes / 2) return RAD_OK;
    std::lock_guard<std::mutex> l(mu_);
    lru_.push_front(Entry{ h, page_pixels, pdf, pages, bytes });
    cached_ += bytes;
    while (cached_ > (size_t)o_.cache_bytes && !lru_.empty()) {
        cached_ -= lru_.back().bytes;
        lru_.pop_back();
    }
    return RAD_OK;
}

#if defined(_WIN32)
int DocReader::run(const std::vector<uint8_t>& pdf, int64_t page_pixels, int64_t max_pages,
                   DocPages* out, DocError* e, int64_t* n_pages, std::string* why) {
    if (path_.empty()) {
        *e = DocError::NoReader;
        *why = "this build has no PDF reader (rad-pdf.exe beside radiance.exe)";
        return RAD_E_UNSUPPORTED;
    }
    auto internal = [&](const std::string& w) {
        *e = DocError::Internal;
        *why = w;
        return RAD_E_IO;
    };
    /* Three pipes; only the reader's ends are inheritable, and only those three go to it
     * (PROC_THREAD_ATTRIBUTE_HANDLE_LIST), whatever else the server holds inheritable. */
    SECURITY_ATTRIBUTES sa{ sizeof sa, nullptr, TRUE };
    HANDLE a = nullptr, b = nullptr;
    if (!CreatePipe(&a, &b, &sa, 1 << 16)) return internal("CreatePipe failed");
    Handle in_r(a), in_w(b);
    if (!CreatePipe(&a, &b, &sa, 1 << 16)) return internal("CreatePipe failed");
    Handle out_r(a), out_w(b);
    if (!CreatePipe(&a, &b, &sa, 1 << 12)) return internal("CreatePipe failed");
    Handle err_r(a), err_w(b);
    for (HANDLE x : { in_w.h, out_r.h, err_r.h }) SetHandleInformation(x, HANDLE_FLAG_INHERIT, 0);

    Handle token, job;
    std::string w;
    if (!reader_token(&token, &w)) return internal(w);
    if (!reader_job(o_.reader_mem_mib, std::max(1, o_.timeout_s), &job, &w)) return internal(w);

    HANDLE inherit[3] = { in_r.h, out_w.h, err_w.h };
    DWORD64 mitigation =
        PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_ON |
        PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_REMOTE_ALWAYS_ON |
        PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_LOW_LABEL_ALWAYS_ON |
        PROCESS_CREATION_MITIGATION_POLICY_STRICT_HANDLE_CHECKS_ALWAYS_ON |
        PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON;
    /* No children. This is also why the reader is started DETACHED_PROCESS, not CREATE_NO_WINDOW:
     * a console process given no window still gets a conhost.exe, a child this policy forbids, and
     * then fails to start (0xC0000142). Detached it has no console; its stdio are the pipes. */
    DWORD child_policy = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 3, 0, &attr_size);
    std::vector<uint8_t> attr_buf(attr_size);
    auto* attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)attr_buf.data();
    if (!InitializeProcThreadAttributeList(attrs, 3, 0, &attr_size))
        return internal("InitializeProcThreadAttributeList failed");
    struct AttrGuard {
        LPPROC_THREAD_ATTRIBUTE_LIST l;
        ~AttrGuard() { DeleteProcThreadAttributeList(l); }
    } attr_guard{ attrs };
    if (!UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                                   sizeof inherit, nullptr, nullptr) ||
        !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, &mitigation,
                                   sizeof mitigation, nullptr, nullptr) ||
        !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY,
                                   &child_policy, sizeof child_policy, nullptr, nullptr))
        return internal("UpdateProcThreadAttribute failed (" + std::to_string(GetLastError()) + ")");

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = in_r.h;
    si.StartupInfo.hStdOutput = out_w.h;
    si.StartupInfo.hStdError = err_w.h;
    si.lpAttributeList = attrs;

    const std::wstring exe = widen(path_);
    std::wstring cmd = quote_arg(exe);
    for (const std::string& s : reader_args(o_, page_pixels, max_pages)) cmd += L" " + quote_arg(widen(s));
    /* No environment but SystemRoot, which system DLLs look for: the server's (an API key
     * variable among it) has no business in a process that parses strangers' files. */
    std::wstring env;
    {
        wchar_t sr[MAX_PATH] = {};
        const DWORD n = GetEnvironmentVariableW(L"SystemRoot", sr, MAX_PATH);
        if (n > 0 && n < MAX_PATH) { env += L"SystemRoot="; env += sr; env.push_back(L'\0'); }
        env.push_back(L'\0');
    }
    /* The reader's directory as its working directory: it opens nothing, so any will do, and this
     * one holds no user data. */
    std::wstring cwd = exe.substr(0, exe.find_last_of(L"\\/") == std::wstring::npos
                                         ? 0 : exe.find_last_of(L"\\/") + 1);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessAsUserW(token.h, exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                              CREATE_SUSPENDED | DETACHED_PROCESS | CREATE_UNICODE_ENVIRONMENT |
                                  EXTENDED_STARTUPINFO_PRESENT | CREATE_BREAKAWAY_FROM_JOB,
                              env.data(), cwd.empty() ? nullptr : cwd.c_str(),
                              &si.StartupInfo, &pi)) {
        const DWORD ge = GetLastError();
        /* The server may itself run in a job that forbids breakaway (a runner's kill-on-close
         * job): then the reader is nested inside it, which Windows allows. */
        if (ge != ERROR_ACCESS_DENIED ||
            !CreateProcessAsUserW(token.h, exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                  CREATE_SUSPENDED | DETACHED_PROCESS | CREATE_UNICODE_ENVIRONMENT |
                                      EXTENDED_STARTUPINFO_PRESENT,
                                  env.data(), cwd.empty() ? nullptr : cwd.c_str(),
                                  &si.StartupInfo, &pi))
            return internal("could not start " + path_ + " (" + std::to_string(ge) + "/" +
                            std::to_string(GetLastError()) +
                            "); the reader runs restricted and needs RESTRICTED granted read+execute "
                            "on it: icacls rad-pdf.exe /grant *S-1-5-12:(RX)");
    }
    Handle proc(pi.hProcess), thread(pi.hThread);
    if (!AssignProcessToJobObject(job.h, proc.h)) {
        TerminateProcess(proc.h, 1);
        return internal("the reader could not be put in its job (" + std::to_string(GetLastError()) + ")");
    }
    ResumeThread(thread.h);
    in_r.reset();
    out_w.reset();
    err_w.reset();

    /* Three threads move the bytes (anonymous pipes have no overlapped I/O): the PDF in, the pages
     * out a page at a time, stderr. This thread keeps the wall clock; past it the job ends the
     * reader, its pipes break and the threads finish. */
    DocPageStream ps;
    ps.page_pixels = page_pixels;
    ps.out = out;
    std::string err_text;
    bool fault = false;
    std::thread writer([&] {
        size_t sent = 0;
        while (sent < pdf.size()) {
            DWORD wn = 0;
            const DWORD chunk = (DWORD)std::min<size_t>(pdf.size() - sent, 1 << 16);
            if (!WriteFile(in_w.h, pdf.data() + sent, chunk, &wn, nullptr) || wn == 0) break;
            sent += wn;
        }
        in_w.reset();
    });
    std::thread reader([&] {
        uint8_t chunk[1 << 16];
        for (;;) {
            DWORD rn = 0;
            if (!ReadFile(out_r.h, chunk, sizeof chunk, &rn, nullptr) || rn == 0) break;
            if (fault) continue;   // drain, so the reader is never stuck on a full pipe
            ps.buf.insert(ps.buf.end(), chunk, chunk + rn);
            if (!ps.take()) {
                fault = true;
                TerminateJobObject(job.h, 1);
            }
        }
    });
    std::thread errs([&] {
        char chunk[4096];
        for (;;) {
            DWORD rn = 0;
            if (!ReadFile(err_r.h, chunk, sizeof chunk, &rn, nullptr) || rn == 0) break;
            if (err_text.size() < 4096) err_text.append(chunk, rn);
        }
    });
    const DWORD wait_ms = (DWORD)std::min<int64_t>((int64_t)o_.timeout_s * 1000, 0x7ffffffe);
    const bool timed_out = WaitForSingleObject(proc.h, wait_ms) == WAIT_TIMEOUT;
    if (timed_out) {
        TerminateJobObject(job.h, 1);
        WaitForSingleObject(proc.h, 10000);
    }
    writer.join();
    reader.join();
    errs.join();
    DWORD code = 0;
    GetExitCodeProcess(proc.h, &code);

    if (timed_out) {
        *e = DocError::Timeout;
        *why = "the PDF could not be read in " + std::to_string(o_.timeout_s) + " s";
        return RAD_E_INVAL;
    }
    if (fault) return internal("the PDF reader's output: " + ps.why);
    /* The job ends a reader past its CPU time with ERROR_NOT_ENOUGH_QUOTA. */
    if (code == ERROR_NOT_ENOUGH_QUOTA) {
        *e = DocError::Timeout;
        *why = "the PDF took more than " + std::to_string(o_.timeout_s) + " s of CPU to read";
        return RAD_E_INVAL;
    }
    /* An exception code (an access violation, a stack overflow, a failed allocation past the
     * job's memory bound) is a crash on this file. */
    if (code >= 0xC0000000u) {
        *e = DocError::Crashed;
        char hex[16];
        std::snprintf(hex, sizeof hex, "0x%08lX", (unsigned long)code);
        *why = std::string("the PDF reader stopped on this file (") + hex + ")";
        return RAD_E_INVAL;
    }
    return reader_outcome((int)code, err_text, ps, out, o_, e, n_pages, why);
}
#else
int DocReader::run(const std::vector<uint8_t>& pdf, int64_t page_pixels, int64_t max_pages,
                   DocPages* out, DocError* e, int64_t* n_pages, std::string* why) {
    if (path_.empty()) {
        *e = DocError::NoReader;
        *why = "this build has no PDF reader (rad-pdf; build with -DRAD_PDFIUM_DIR)";
        return RAD_E_UNSUPPORTED;
    }
    int pin[2], pout[2], perr[2];
    if (pipe2(pin, O_CLOEXEC) != 0) { *e = DocError::Internal; *why = "pipe failed"; return RAD_E_IO; }
    Fd in_r{ pin[0] }, in_w{ pin[1] };
    if (pipe2(pout, O_CLOEXEC) != 0) { *e = DocError::Internal; *why = "pipe failed"; return RAD_E_IO; }
    Fd out_r{ pout[0] }, out_w{ pout[1] };
    if (pipe2(perr, O_CLOEXEC) != 0) { *e = DocError::Internal; *why = "pipe failed"; return RAD_E_IO; }
    Fd err_r{ perr[0] }, err_w{ perr[1] };
    std::vector<std::string> args = reader_args(o_, page_pixels, max_pages);
    args.insert(args.begin(), path_);
    std::vector<char*> argv;
    for (std::string& s : args) argv.push_back(s.data());
    argv.push_back(nullptr);
    char* envp[] = { nullptr };
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in_r.fd, 0);
    posix_spawn_file_actions_adddup2(&fa, out_w.fd, 1);
    posix_spawn_file_actions_adddup2(&fa, err_w.fd, 2);
    pid_t pid = -1;
    const int sp = posix_spawn(&pid, path_.c_str(), &fa, nullptr, argv.data(), envp);
    posix_spawn_file_actions_destroy(&fa);
    if (sp != 0) {
        *e = DocError::Internal;
        *why = "could not start " + path_ + ": " + std::strerror(sp);
        return RAD_E_IO;
    }
    in_r.reset();
    out_w.reset();
    err_w.reset();
    for (int fd : { in_w.fd, out_r.fd, err_r.fd }) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    sigset_t pipe_set, old_set;
    sigemptyset(&pipe_set);
    sigaddset(&pipe_set, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_set, &old_set);
    DocPageStream ps;
    ps.page_pixels = page_pixels;
    ps.out = out;
    std::string err_text;
    size_t sent = 0;
    bool timed_out = false, fault = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(o_.timeout_s);
    uint8_t chunk[1 << 16];
    while (out_r.fd >= 0 || err_r.fd >= 0) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now()).count();
        if (left <= 0) { timed_out = true; break; }
        struct pollfd fds[3];
        int nf = 0, iw = -1, io = -1, ie = -1;
        if (in_w.fd >= 0) { iw = nf; fds[nf++] = { in_w.fd, POLLOUT, 0 }; }
        if (out_r.fd >= 0) { io = nf; fds[nf++] = { out_r.fd, POLLIN, 0 }; }
        if (err_r.fd >= 0) { ie = nf; fds[nf++] = { err_r.fd, POLLIN, 0 }; }
        const int pr = poll(fds, nf, (int)std::min<int64_t>(left, 1000));
        if (pr < 0 && errno != EINTR) { fault = true; ps.why = "poll failed"; break; }
        if (pr <= 0) continue;
        if (iw >= 0 && fds[iw].revents) {
            const ssize_t wr = write(in_w.fd, pdf.data() + sent, pdf.size() - sent);
            if (wr > 0) sent += (size_t)wr;
            if ((wr < 0 && errno != EAGAIN && errno != EINTR) || sent == pdf.size()) in_w.reset();
        }
        if (io >= 0 && fds[io].revents) {
            const ssize_t r = ::read(out_r.fd, chunk, sizeof chunk);
            if (r > 0) {
                ps.buf.insert(ps.buf.end(), chunk, chunk + r);
                if (!ps.take()) { fault = true; break; }
            } else if (r == 0 || (errno != EAGAIN && errno != EINTR)) {
                out_r.reset();
            }
        }
        if (ie >= 0 && fds[ie].revents) {
            const ssize_t r = ::read(err_r.fd, chunk, sizeof chunk);
            if (r > 0 && err_text.size() < 4096) err_text.append((const char*)chunk, (size_t)r);
            else if (r == 0 || (r < 0 && errno != EAGAIN && errno != EINTR)) err_r.reset();
        }
    }
    if (timed_out || fault) kill(pid, SIGKILL);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    const struct timespec zero = { 0, 0 };
    while (sigtimedwait(&pipe_set, nullptr, &zero) > 0) {}
    pthread_sigmask(SIG_SETMASK, &old_set, nullptr);
    if (timed_out) {
        *e = DocError::Timeout;
        *why = "the PDF could not be read in " + std::to_string(o_.timeout_s) + " s";
        return RAD_E_INVAL;
    }
    if (fault) {
        *e = DocError::Internal;
        *why = "the PDF reader's output: " + ps.why;
        return RAD_E_IO;
    }
    if (WIFSIGNALED(st)) {
        const int sig = WTERMSIG(st);
        *e = sig == SIGXCPU ? DocError::Timeout : DocError::Crashed;
        *why = sig == SIGXCPU ? "the PDF took more than " + std::to_string(o_.timeout_s) +
                                    " s of CPU to read"
                              : "the PDF reader stopped on this file (signal " +
                                    std::to_string(sig) + ")";
        return RAD_E_INVAL;
    }
    return reader_outcome(WIFEXITED(st) ? WEXITSTATUS(st) : -1, err_text, ps, out, o_, e, n_pages,
                          why);
}
#endif

int expand_document(const json& part, const std::string& type, const std::string& field,
                    DocReader* r, bool pictures, int64_t* pages_left, int* n_docs, json* parts,
                    std::vector<std::pair<MediaKind, std::vector<uint8_t>>>* media,
                    ApiError* err) {
    const DocOptions& o = r->options();
    /* OpenAI's chat part nests its fields under "file"; the Responses part has them at its top. */
    const bool nested = type == "file";
    const std::string at = nested ? field + ".file" : field;
    const json* f = &part;
    if (nested) {
        auto it = part.find("file");
        if (it == part.end() || !it->is_object()) {
            *err = err_bad(at, "expected {\"file_data\": ..., \"filename\": ...}");
            return RAD_E_INVAL;
        }
        f = &*it;
    }
    std::string name, data, detail;
    if (!member_str(*f, "filename", (at + ".filename").c_str(), &name, err) ||
        !member_str(*f, "file_data", (at + ".file_data").c_str(), &data, err) ||
        !member_str(part, "detail", (field + ".detail").c_str(), &detail, err))
        return RAD_E_INVAL;
    if (f->contains("file_id")) {
        *err = err_unsupported(at + ".file_id", "this server has no Files API; send the file inline "
                                                "as file_data");
        return RAD_E_UNSUPPORTED;
    }
    if (f->contains("file_url")) {
        *err = err_unsupported(at + ".file_url", "the server does not fetch URLs on a request's "
                                                 "behalf; send the file inline as file_data");
        return RAD_E_UNSUPPORTED;
    }
    if (data.empty()) {
        *err = err_bad(at + ".file_data", "required: the file as base64 or a base64 data: URL");
        return RAD_E_INVAL;
    }
    if ((int64_t)data.size() / 4 * 3 > o.max_bytes + 3) {
        *err = err_bad(at + ".file_data", "the file is over " + std::to_string(o.max_bytes >> 20) +
                                              " MiB, the most this server reads (--document-max-mib)");
        return RAD_E_INVAL;
    }
    std::vector<uint8_t> bytes;
    RAD_TRY(decode_base64_or_data_url(data, at + ".file_data", &bytes, err, false));
    if ((int64_t)bytes.size() > o.max_bytes) {
        *err = err_bad(at + ".file_data", "the file is over " + std::to_string(o.max_bytes >> 20) +
                                              " MiB, the most this server reads (--document-max-mib)");
        return RAD_E_INVAL;
    }
    if (!looks_like_pdf(bytes)) {
        /* A text file, as NX-12 reads one, within the documents' size bound. */
        std::string text;
        const int rc = lower_text_document(part, type, field, o.max_bytes, n_docs, &text, err);
        if (rc != RAD_OK) {
            /* NX-12's refusal says there is no PDF reader; here there is one. */
            static const std::string kNoReader = "this server reads UTF-8 text files only (no PDF reader)";
            const size_t at = err->message.find(kNoReader);
            if (at != std::string::npos)
                err->message.replace(at, kNoReader.size(), "this server reads PDFs and UTF-8 text files");
            return rc;
        }
        parts->push_back(text_part(std::move(text)));
        return RAD_OK;
    }
    ++*n_docs;
    if (name.empty()) name = "document " + std::to_string(*n_docs);
    name = without_marker(name);

    int64_t tokens = o.page_tokens;
    if (detail == "low") tokens = std::min<int64_t>(512, o.page_tokens);
    else if (detail == "high") tokens = 2 * (int64_t)o.page_tokens;
    else if (!detail.empty() && detail != "auto") {
        *err = err_bad(field + ".detail", "must be \"low\", \"high\" or \"auto\"");
        return RAD_E_INVAL;
    }
    const bool show = pictures && o.layers != DocOptions::Layers::Text;
    const bool words = o.layers != DocOptions::Layers::Image || !show;
    const int64_t page_pixels = show ? tokens * o.token_pixels : 0;

    std::shared_ptr<const DocPages> pages;
    DocError de = DocError::None;
    int64_t n_in_doc = 0;
    std::string why;
    const int rc = r->read(bytes, page_pixels, *pages_left, &pages, &de, &n_in_doc, &why);
    if (rc != RAD_OK) {
        switch (de) {
        case DocError::NoReader: *err = err_not_implemented(why); break;
        case DocError::TooManyPages: {
            std::string m = "the PDF has " + std::to_string(n_in_doc) + " pages; this server reads " +
                            std::to_string(o.max_pages) + " a request (--document-max-pages)";
            if (*pages_left < o.max_pages)
                m += ", and the request's earlier files took " +
                     std::to_string(o.max_pages - *pages_left);
            *err = err_bad(at + ".file_data", m);
            break;
        }
        case DocError::Internal: *err = err_internal(why); break;
        default: *err = err_bad(at + ".file_data", why); break;
        }
        return rc;
    }
    *pages_left -= (int64_t)pages->size();

    const std::string of = " of " + std::to_string(pages->size()) + " ---\n";
    for (size_t i = 0; i < pages->size(); ++i) {
        const DocPage& pg = (*pages)[i];
        const std::string head = "--- " + name + ", page " + std::to_string(i + 1) + of;
        std::string body = without_marker(pg.text);
        if (body.empty())
            body = show ? "(no text on this page)"
                        : "(no text on this page, and no picture of it was sent)";
        if (show && !pg.png.empty()) {
            parts->push_back(text_part(head));
            parts->push_back(json{ { "type", "media_marker" }, { "text", RAD_MEDIA_MARKER } });
            media->emplace_back(MediaKind::Image, pg.png);
            if (words) parts->push_back(text_part(body));
        } else {
            parts->push_back(text_part(head + body));
        }
    }
    return RAD_OK;
}

}  // namespace server
}  // namespace rad
