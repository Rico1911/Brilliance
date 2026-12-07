#include "rad_test.h"
#include "build/alias_span.h"
#include "rad_builder.h"
using namespace rad;
TEST(alias_span_rejects_overflow_and_out_of_bounds) {
    int64_t off=-7;
    CHECK(alias_byte_span(4096,4096LL*4096*2,1024,1536LL*4096*2,&off));
    CHECK_EQ(off,1024LL*4096*2);
    CHECK(alias_byte_span(1,INT64_MAX,0,INT64_MAX,&off));
    CHECK_EQ(off,0);
    CHECK(alias_byte_span(1,INT64_MAX,1,0,&off));
    CHECK_EQ(off,INT64_MAX);
    CHECK(!alias_byte_span(1,INT64_MAX,1,1,&off));
    CHECK_EQ(off,INT64_MAX);
    CHECK(!alias_byte_span(2,INT64_MAX-1,INT64_MAX,1,&off));
    CHECK(!alias_byte_span(2,INT64_MAX-1,1,INT64_MAX,&off));
    CHECK(!alias_byte_span(1,INT64_MAX,-1,1,&off));
    CHECK(!alias_byte_span(1,INT64_MAX,0,-1,&off));
    CHECK(!alias_byte_span(0,100,0,1,&off));
    CHECK(!alias_byte_span(3,100,0,1,&off));
    CHECK(!alias_byte_span(1,0,0,0,&off));
    CHECK(!alias_byte_span(1,1,0,1,nullptr));
}
TEST(kv_row_geometry_null_and_explicit_width) {
    CHECK_EQ(rad_kv_group_row_elems(nullptr),0LL);
    RadKVGroupDecl d{};
    d.kind=RAD_KV_FULL;d.dtype=RAD_BF16;d.head_dim=128;
    CHECK_EQ(rad_kv_group_row_elems(&d),rad_kv_row_elems(d.dtype,d.head_dim));
    d.state_dim[0]=256;
    CHECK_EQ(rad_kv_group_row_elems(&d),256LL);
    d.kind=RAD_KV_LINEAR;
    CHECK_EQ(rad_kv_group_row_elems(&d),rad_kv_row_elems(d.dtype,d.head_dim));
}
RAD_TEST_MAIN()
