/* Brilliance: a vocoder converted before radiance 2.5.0 reads its weights under the names ltx2.cpp
 * declared then (audio_codec::BigVganLayout::pre250_names), and one converted since reads the
 * block's own names.
 *
 * Host only: the core Builder over libref's rows declares a two-stage BigVGAN against a container
 * that holds either naming (Builder::set_sources stands in for the .rad's index), and every
 * declared weight's source must be an entry that container holds, with its shape. */
#include "rad_test.h"

#include "build/rad_build.h"
#include "plugin/registry.h"

#include <arch/rad_arch.h>
#include <arch/rad_block_audio_codec.h>

#include <map>
#include <string>
#include <vector>

using namespace rad;
namespace AR = rad::arch;

namespace {

constexpr int64_t kIn = 4, kHid = 8, kOut = 2, kRows = 4;
const std::vector<int64_t> kRates = { 2, 2 }, kKs = { 4, 4 }, kRk = { 3, 7, 11 };

using Table = std::map<std::string, std::vector<int64_t>>;

/* The container's entries, by name and shape: the pre-2.5 names (ltx2.cpp before 2.5.0), or the
 * names BigVgan declares. */
Table container(bool old) {
    Table t;
    const char* dn = "voc";
    auto put = [&](const std::string& n, std::vector<int64_t> s) { t[n] = std::move(s); };
    auto act = [&](const std::string& base, int64_t ch) {
        if (old) {
            put(base + ".act.alpha", { ch });
            put(base + ".act.beta", { ch });
            put(base + ".upsample.filter", { 1, 1, 12 });
            put(base + ".downsample.filter", { 1, 1, 12 });
        } else {
            put(base + ".alpha", { ch });
            put(base + ".beta", { ch });
            put(base + ".up", { 1, 1, 12 });
            put(base + ".down", { 1, 1, 12 });
        }
    };
    put(std::string(dn) + ".conv_in.weight", { kHid, kIn, 7 });
    put(std::string(dn) + ".conv_in.bias", { kHid });
    for (size_t s = 0; s < kRates.size(); ++s) {
        const int64_t ci = kHid >> s, co = kHid >> (s + 1);
        const std::string S = std::to_string(s);
        const std::string up = old ? std::string(dn) + ".upsamplers." + S
                                   : std::string(dn) + ".s" + S + ".up";
        put(up + ".weight", { ci, co, kKs[s] });
        put(up + ".bias", { co });
        for (int j = 0; j < 3; ++j)
            for (int d = 0; d < 3; ++d) {
                const std::string R = std::to_string((int)s * 3 + j), D = std::to_string(d);
                const std::string nb = std::string(dn) + ".s" + S + ".amp" + std::to_string(j) +
                                       ".d" + D;
                for (int k = 1; k <= 2; ++k) {
                    const std::string K = std::to_string(k);
                    act(old ? std::string(dn) + ".resnets." + R + ".acts" + K + "." + D
                            : nb + ".act" + K, co);
                    const std::string cv = old ? std::string(dn) + ".resnets." + R + ".convs" + K +
                                                     "." + D
                                               : nb + ".conv" + K;
                    put(cv + ".weight", { co, co, kRk[(size_t)j] });
                    put(cv + ".bias", { co });
                }
            }
    }
    const int64_t cn = kHid >> kRates.size();
    act(std::string(dn) + ".act_out", cn);
    put(std::string(dn) + ".conv_out.weight", { kOut, cn, 7 });
    return t;
}

RadModelMeta meta() {
    RadModelMeta m{};
    m.arch_id = "ltx2";
    m.name = "ltx2_vocoder_names_test";
    m.quant = "f32";
    m.n_layers = 1;
    m.n_embd = 64;
    return m;
}

RadBuildCtx ctx() {
    RadBuildCtx c{};
    c.rank = 0;
    c.world_size = 1;
    c.max_tok = 64;
    c.max_seqs = 1;
    c.max_ctx = 64;
    c.scope = "";
    return c;
}

/* Declares the vocoder against `tab` with the probe ltx2.cpp makes, and returns the declared
 * weights' (name, source) pairs. */
struct Declared {
    bool probe = false;
    int rc = RAD_E_INVAL;
    std::vector<std::string> errors;
    std::vector<std::pair<std::string, std::string>> weights;
};

Declared declare(Registry& reg, const Table& tab) {
    Declared out;
    Builder b(reg, meta(), ctx());
    b.set_sources([&tab](const std::string& name, const Program&, WeightSource* ws) -> int {
        const auto it = tab.find(name);
        if (it == tab.end()) return RAD_E_NOTFOUND;
        ws->enc = rad_enc_plain(RAD_F32);
        ws->rank = (uint32_t)it->second.size();
        for (size_t i = 0; i < it->second.size(); ++i) ws->shape[i] = it->second[i];
        return RAD_OK;
    });
    RadBuilder* rb = &b;
    AR::Names nm("");
    AR::audio_codec::BigVganLayout lay{};
    RadEncoding enc0{};
    lay.pre250_names = AR::weight_enc(rb, nm.f("%s.upsamplers.0.weight", "voc"), &enc0);
    out.probe = lay.pre250_names;
    const rad_buf in = AR::decl_b(rb, "voc.in", RAD_F32, { kRows, kIn });
    std::vector<rad_buf> cu;
    for (size_t i = 0; i <= kRates.size(); ++i)
        cu.push_back(AR::decl_b(rb, nm.f("voc.cu%zu", i), RAD_I32, { 2 }, RAD_BUF_PERSIST));
    AR::audio_codec::BigVgan bv{};
    out.rc = bv.declare(rb, nm, lay, "voc", "vocoder", kIn, kHid, kOut, kRows, kRates, kKs, kRk, in,
                        cu, 0);
    out.errors = b.errors();
    const Program& p = b.program();
    for (size_t i = 1; i < p.weights.size(); ++i)
        out.weights.push_back({ p.weights[i].name, p.weights[i].source });
    return out;
}

/* Every declared weight reads an entry the container holds, at the declared extents. */
void check_sources(const Declared& d, const Table& tab) {
    REQUIRE_EQ(d.rc, RAD_OK);
    CHECK(d.errors.empty());
    for (const std::string& e : d.errors) std::fprintf(stderr, "  builder: %s\n", e.c_str());
    CHECK_EQ(d.weights.size(), tab.size());
    for (const auto& w : d.weights)
        if (!tab.count(w.second)) {
            std::fprintf(stderr, "  %s reads %s, which the container does not hold\n",
                         w.first.c_str(), w.second.c_str());
            CHECK(false);
        }
}

std::string source_of(const Declared& d, const std::string& name) {
    for (const auto& w : d.weights)
        if (w.first == name) return w.second;
    return "(not declared)";
}

}  // namespace

TEST(a_vocoder_converted_before_2_5_reads_its_old_names) {
    Registry reg;
    REQUIRE_EQ(reg.load_dir(home() + "/kernels", { "libref" }), RAD_OK);
    const Table tab = container(true);
    const Declared d = declare(reg, tab);
    CHECK(d.probe);
    check_sources(d, tab);
    CHECK_EQ(source_of(d, "voc.s0.up.weight"), std::string("voc.upsamplers.0.weight"));
    CHECK_EQ(source_of(d, "voc.s1.up.bias"), std::string("voc.upsamplers.1.bias"));
    CHECK_EQ(source_of(d, "voc.s1.amp2.d1.conv2.weight"), std::string("voc.resnets.5.convs2.1.weight"));
    CHECK_EQ(source_of(d, "voc.s0.amp1.d2.act1.down"),
             std::string("voc.resnets.1.acts1.2.downsample.filter"));
    CHECK_EQ(source_of(d, "voc.s0.amp0.d0.act2.alpha"), std::string("voc.resnets.0.acts2.0.act.alpha"));
    CHECK_EQ(source_of(d, "voc.act_out.beta"), std::string("voc.act_out.act.beta"));
    CHECK_EQ(source_of(d, "voc.conv_in.weight"), std::string("voc.conv_in.weight"));
    CHECK_EQ(source_of(d, "voc.conv_out.weight"), std::string("voc.conv_out.weight"));
}

TEST(a_vocoder_converted_since_2_5_reads_the_blocks_own_names) {
    Registry reg;
    REQUIRE_EQ(reg.load_dir(home() + "/kernels", { "libref" }), RAD_OK);
    const Table tab = container(false);
    const Declared d = declare(reg, tab);
    CHECK(!d.probe);
    check_sources(d, tab);
    for (const auto& w : d.weights) CHECK_EQ(w.first, w.second);
}

RAD_TEST_MAIN()
