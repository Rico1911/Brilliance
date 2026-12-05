/* Brilliance (0.4.0, GitHub #5): the host link each serving card carries, measured at startup.
 *
 * Windows reports every card's link as the slot's width and generation ("Gen5 x16"), which says
 * what the link was trained to, not what it carries: a riser that falls back a generation, a slot
 * wired through the chipset, or a link trained narrower all read the same. So the engine times a
 * short copy each way between pinned host memory and each card (link_probe_card), prints one line
 * a card, and warns when one card carries much less than the fastest (link_slow_warning): prefill
 * and every multi-card step run at the slowest card's pace.
 *
 * `link-probe: off` (--link-probe off, BRILLIANCE_MODEL_LINK_PROBE=off) measures and prints nothing.
 * Nothing is kept: the figures go to the log and the startup report's findings only. The probe
 * changes no output: it copies into its own buffers, freed before it returns. */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rad {
namespace diag {

/* One card's figures. A direction that could not be measured is 0. Plain data, so a process-per-
 * card job exchanges it as bytes (Ctl::agree_all). */
struct LinkFigure {
    int32_t rank = -1;
    int32_t device = -1;
    int32_t bus = -1;          /* PCI bus number, -1 when the runtime does not say */
    int32_t rsv = 0;
    double  h2d_gbs = 0.0;     /* host to card, GB/s (1e9 bytes a second) */
    double  d2h_gbs = 0.0;     /* card to host */
};

/* The bytes each copy moves: a few tens of MiB, about 20 ms a card on Gen5 x8 and 40 on Gen4 x4
 * for the whole probe (one warm-up and three timed copies each way). */
constexpr int64_t kLinkProbeBytes = (int64_t)32 << 20;

/* A card's slow-link threshold: below this fraction of the fastest card's figure. */
constexpr double kLinkSlowRatio = 0.5;

/* Measures `device`'s link: a pinned host buffer and a device buffer of `bytes`, one warm-up and
 * three timed copies each way on a stream of its own, the fastest of each kept. Binds `device` as
 * the calling thread's current device. RAD_OK with the figures (a direction that failed reads 0),
 * or an error when the buffers or the stream could not be made; the buffers are freed either way.
 * The pinned buffer goes through the device layer's allocator, inside the pin accounting. */
int link_probe_card(int device, int64_t bytes, LinkFigure* out);

/* The PCI bus number in an address such as "0000:09:00.0", -1 when it does not parse. */
int link_bus_of(const std::string& bdf);

/* A card's figure for the comparison: the slower direction, which is what a step that moves data
 * both ways waits for. 0 when either is unknown. */
double link_rate(const LinkFigure& f);

/* "link: rank 1 (bus 9) host->card 13.4 GB/s, card->host 12.9 GB/s" (no level tag). */
std::string link_line(const LinkFigure& f);

/* With two or more measured cards, the warning for every card under kLinkSlowRatio of the fastest,
 * in one message (no level tag); "" when none is, or fewer than two cards have figures. */
std::string link_slow_warning(const std::vector<LinkFigure>& figs);

}  /* namespace diag */
}  /* namespace rad */
