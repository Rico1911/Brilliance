/* Brilliance (0.4.0, GitHub #5): the startup link probe (linkprobe.h). */
#include "diag/linkprobe.h"

#include "device/device.h"
#include "rad_internal.h"

#include <cstdio>

namespace rad {
namespace diag {

int link_bus_of(const std::string& bdf) {
    unsigned dom = 0, b = 0, d = 0, f = 0;
    if (std::sscanf(bdf.c_str(), "%x:%x:%x.%x", &dom, &b, &d, &f) == 4) return (int)b;
    if (std::sscanf(bdf.c_str(), "%x:%x.%x", &b, &d, &f) == 3) return (int)b;
    return -1;
}

int link_probe_card(int device, int64_t bytes, LinkFigure* out) {
    out->device = device;
    out->bus = link_bus_of(dev_pci_address(device));
    out->h2d_gbs = out->d2h_gbs = 0.0;
    if (bytes <= 0) return RAD_E_INVAL;
    if (rad_dev_set(device) < 0) return RAD_E_DEVICE;
    void* h = rad_dev_alloc(bytes, RAD_MEM_HOST_PINNED);
    void* d = h ? rad_dev_alloc(bytes, RAD_MEM_DEVICE) : nullptr;
    RadStream s = nullptr;
    const bool made = h && d && rad_stream_create(&s, 0) == RAD_OK && s;
    if (made) {
        double best_up = 0.0, best_down = 0.0;   /* seconds, the fastest timed copy each way */
        bool ok = true;
        for (int i = 0; ok && i < 4; ++i) {
            const uint64_t t0 = rad_mono_ns();
            ok = rad_memcpy_async(d, h, bytes, s) == RAD_OK && rad_stream_sync(s) == RAD_OK;
            const uint64_t t1 = rad_mono_ns();
            ok = ok && rad_memcpy_async(h, d, bytes, s) == RAD_OK && rad_stream_sync(s) == RAD_OK;
            const uint64_t t2 = rad_mono_ns();
            if (!ok || i == 0) continue;
            const double up = (double)(t1 - t0) * 1e-9, down = (double)(t2 - t1) * 1e-9;
            if (up > 0.0 && (best_up <= 0.0 || up < best_up)) best_up = up;
            if (down > 0.0 && (best_down <= 0.0 || down < best_down)) best_down = down;
        }
        if (ok && best_up > 0.0) out->h2d_gbs = (double)bytes / best_up / 1e9;
        if (ok && best_down > 0.0) out->d2h_gbs = (double)bytes / best_down / 1e9;
        if (!ok) (void)rad_dev_last_error();   /* read off: the probe's failure is not the engine's */
    }
    if (s) rad_stream_destroy(s);
    if (d) rad_dev_free(d, RAD_MEM_DEVICE);
    if (h) rad_dev_free(h, RAD_MEM_HOST_PINNED);
    return made ? RAD_OK : RAD_E_NOMEM;
}

double link_rate(const LinkFigure& f) {
    if (f.h2d_gbs <= 0.0 || f.d2h_gbs <= 0.0) return 0.0;
    return f.h2d_gbs < f.d2h_gbs ? f.h2d_gbs : f.d2h_gbs;
}

static std::string who(const LinkFigure& f) {
    return f.bus >= 0 ? fmt("rank %d (bus %d)", f.rank, f.bus) : fmt("rank %d (device %d)", f.rank, f.device);
}

static std::string gbs(double v) {
    return v > 0.0 ? fmt("%.1f GB/s", v) : std::string("not measured");
}

std::string link_line(const LinkFigure& f) {
    return fmt("link: %s host->card %s, card->host %s", who(f).c_str(), gbs(f.h2d_gbs).c_str(),
               gbs(f.d2h_gbs).c_str());
}

std::string link_slow_warning(const std::vector<LinkFigure>& figs) {
    int n = 0;
    const LinkFigure* top = nullptr;
    for (const LinkFigure& f : figs) {
        if (link_rate(f) <= 0.0) continue;
        ++n;
        if (!top || link_rate(f) > link_rate(*top)) top = &f;
    }
    if (n < 2 || !top) return std::string();
    const double best = link_rate(*top);
    std::string slow;
    int n_slow = 0;
    for (const LinkFigure& f : figs) {
        const double r = link_rate(f);
        if (r <= 0.0 || r >= kLinkSlowRatio * best) continue;
        slow += fmt("%s%s carries %.1f GB/s, %.2f of the fastest card's %.1f GB/s",
                    slow.empty() ? "" : "; ", who(f).c_str(), r, r / best, best);
        ++n_slow;
    }
    if (!n_slow) return std::string();
    return fmt("link: %s; the fastest is %s. Prefill and every step that crosses the cards run at "
               "the slowest card's pace. The usual causes are a riser, a slot wired through the "
               "chipset, or a link trained narrower or at a lower generation than the card's; the "
               "width Windows reports does not show which. link-probe: off stops this probe",
               slow.c_str(), who(*top).c_str());
}

}  /* namespace diag */
}  /* namespace rad */
