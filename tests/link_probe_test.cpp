/* Brilliance (0.4.0, GitHub #5): the startup link probe's lines and its slow-card warning
 * (core/diag/linkprobe.h). Host only: the comparison and the text, from figures given here; the
 * measurement itself is a card's (a one-, two- and four-card launch). */
#include "rad_test.h"

#include "diag/linkprobe.h"

#include <string>
#include <vector>

using namespace rad;
using rad::diag::LinkFigure;

namespace {

LinkFigure fig(int rank, int bus, double up, double down) {
    LinkFigure f{};
    f.rank = rank;
    f.device = rank;
    f.bus = bus;
    f.h2d_gbs = up;
    f.d2h_gbs = down;
    return f;
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

}  // namespace

TEST(the_bus_comes_from_the_pci_address) {
    CHECK_EQ(diag::link_bus_of("0000:09:00.0"), 9);
    CHECK_EQ(diag::link_bus_of("0000:20:00.0"), 32);
    CHECK_EQ(diag::link_bus_of("03:00.0"), 3);
    CHECK_EQ(diag::link_bus_of(""), -1);
    CHECK_EQ(diag::link_bus_of("not an address"), -1);
}

TEST(a_cards_line_names_its_rank_bus_and_both_directions) {
    CHECK_EQ(diag::link_line(fig(1, 9, 13.42, 12.91)),
             std::string("link: rank 1 (bus 9) host->card 13.4 GB/s, card->host 12.9 GB/s"));
    /* No bus from the runtime: the device instead; a direction that failed says so. */
    LinkFigure f = fig(0, -1, 25.0, 0.0);
    CHECK_EQ(diag::link_line(f),
             std::string("link: rank 0 (device 0) host->card 25.0 GB/s, card->host not measured"));
}

TEST(a_cards_rate_is_its_slower_direction) {
    CHECK_EQ(diag::link_rate(fig(0, 3, 13.0, 12.0)), 12.0);
    CHECK_EQ(diag::link_rate(fig(0, 3, 6.0, 12.0)), 6.0);
    CHECK_EQ(diag::link_rate(fig(0, 3, 0.0, 12.0)), 0.0);
}

TEST(one_card_has_nothing_to_compare) {
    CHECK(diag::link_slow_warning({ fig(0, 3, 2.0, 2.0) }).empty());
    CHECK(diag::link_slow_warning({}).empty());
}

TEST(cards_within_half_the_fastest_raise_no_warning) {
    /* The test machine's links: two cards at Gen5 x8, two at x4 -- the slowest at 0.55 of the fastest. */
    CHECK(diag::link_slow_warning({ fig(0, 3, 26.0, 25.0), fig(1, 9, 25.5, 25.0),
                                    fig(2, 6, 14.0, 13.9), fig(3, 32, 13.9, 13.8) })
              .empty());
    /* Exactly half is not under half. */
    CHECK(diag::link_slow_warning({ fig(0, 3, 20.0, 20.0), fig(1, 9, 10.0, 10.0) }).empty());
}

TEST(a_card_under_half_the_fastest_is_named_with_its_ratio) {
    const std::string w = diag::link_slow_warning(
        { fig(0, 3, 26.0, 25.0), fig(1, 9, 25.0, 25.0), fig(2, 6, 14.0, 13.9), fig(3, 32, 6.4, 6.2) });
    CHECK(!w.empty());
    CHECK(has(w, "rank 3 (bus 32) carries 6.2 GB/s, 0.25 of the fastest card's 25.0 GB/s"));
    CHECK(has(w, "the fastest is rank 0 (bus 3)"));
    CHECK(has(w, "slowest card's pace"));
    CHECK(has(w, "riser"));
    CHECK(has(w, "chipset"));
    CHECK(has(w, "link-probe: off"));
    CHECK(!has(w, "rank 2"));
    CHECK(!has(w, "rank 1"));
}

TEST(every_slow_card_is_named_in_the_one_warning) {
    const std::string w = diag::link_slow_warning(
        { fig(0, 3, 24.0, 24.0), fig(1, 9, 10.0, 11.0), fig(2, 6, 24.0, 23.0), fig(3, 32, 5.0, 5.0) });
    CHECK(has(w, "rank 1 (bus 9) carries 10.0 GB/s, 0.42 of the fastest card's 24.0 GB/s; "));
    CHECK(has(w, "rank 3 (bus 32) carries 5.0 GB/s"));
    /* The slow direction counts: rank 0's 24.0 both ways is the fastest. */
    CHECK(has(w, "the fastest is rank 0 (bus 3)"));
}

TEST(a_card_without_figures_is_left_out_of_the_comparison) {
    /* One card measured and one not: nothing to compare. */
    CHECK(diag::link_slow_warning({ fig(0, 3, 24.0, 24.0), fig(1, 9, 0.0, 0.0) }).empty());
    /* An unmeasured card is not called slow. */
    const std::string w = diag::link_slow_warning(
        { fig(0, 3, 24.0, 24.0), fig(1, 9, 0.0, 0.0), fig(2, 6, 4.0, 4.0) });
    CHECK(has(w, "rank 2 (bus 6)"));
    CHECK(!has(w, "rank 1"));
}

RAD_TEST_MAIN()
