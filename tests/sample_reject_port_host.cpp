/* sample_reject_port_test.cpp -- direct host oracle for PR881, no device or model.
 * Standalone harness links accept.cpp + reference and selected AVX sample objects.
 * CMake target integration is deferred until the full sampler caller is wired. */
#include "rad_test.h"
#include "sample/accept.h"
#include "rad_sample.h"
#include "rad_abi.h"
#include <array>
#include <vector>
#include <cmath>
#include <limits>
extern "C" int ref_sample_reject(const RadArgs*, RadStream);
extern "C" int avx_sample_reject_sc(const RadArgs*, RadStream);
extern "C" int avx_sample_reject_v2(const RadArgs*, RadStream);
namespace {
using namespace rad;
RadTensor tensor(void* p,uint32_t d,int64_t m,int64_t n=0) {
    RadTensor t{}; t.data=p; t.dtype=d;
    t.rank=n?2:1; t.shape[0]=m; if(n)t.shape[1]=n; rad_tensor_pack(&t); return t;
}
TEST(reject_explicit_oracle) {
    int32_t ids[]={10,20,30,-1};
    float vals[]={std::log(.2f),std::log(.3f),std::log(.5f),-INFINITY};
    int32_t qids[]={30,10,20,99};
    float q[]={.1f,.6f,.2f,.1f};
    int32_t tok=-1; bool acc=false;
    CHECK_EQ(accept_reject_token(ids,vals,4,10,.6f,q,.1,.2,.4,&tok,&acc,qids,4),RAD_OK);
    CHECK(acc); CHECK_EQ(tok,10);
    CHECK_EQ(accept_reject_token(ids,vals,4,10,.6f,q,.9,.1,.4,&tok,&acc,qids,4),RAD_OK);
    CHECK(!acc); CHECK_EQ(tok,20);
    CHECK_EQ(accept_reject_token(ids,vals,4,10,.6f,q,.9,.5,.4,&tok,&acc,qids,4),RAD_OK);
    CHECK(!acc); CHECK_EQ(tok,30);
    CHECK_EQ(accept_reject_token(ids,vals,4,10,.4f,nullptr,.9,.1,.4,&tok,&acc),RAD_OK);
    CHECK(!acc); CHECK_EQ(tok,20);
    CHECK_EQ(accept_reject_token(ids,vals,4,99,.1f,q,.0,.9,.4,&tok,&acc,qids,4),RAD_OK);
    CHECK(!acc); CHECK_EQ(tok,30);
    CHECK_EQ(accept_reject_token(nullptr,vals,4,10,1,nullptr,.1,.2,.3,&tok),RAD_E_INVAL);
}
TEST(reject_distribution_and_maximal_acceptance) {
    int32_t ids[]={10,20,30};
    float vals[]={std::log(.2f),std::log(.3f),std::log(.5f)};
    int32_t qids[]={30,10,20,99};
    float q[]={.1f,.6f,.2f,.1f};
    int counts[3]={}; int nacc=0;
    constexpr int N=30000;
    for(int i=0;i<N;++i){
        double u=rad_sample_uniform01(0x0123456789abcdefull,i);
        int j=u<.1?0:u<.7?1:u<.9?2:3;
        int32_t y=-1; bool acc=false;
        int rc=accept_reject_token(ids,vals,3,qids[j],q[j],q,
            rad_sample_uniform01(0x42384581ull,i),rad_sample_uniform01(0xf345f123ull,i),
            rad_sample_uniform01(0x7f87578ull,i),&y,&acc,qids,4);
        CHECK_EQ(rc,RAD_OK);
        CHECK(y==10||y==20||y==30);
        if(y==10||y==20||y==30)++counts[y/10-1];
        nacc+=acc;
    }
    const double want[]={.2,.3,.5};
    for(int j=0;j<3;++j)CHECK(std::abs(double(counts[j])/N-want[j])<.015);
    CHECK(std::abs(double(nacc)/N-.5)<.015);
    std::printf("  measured p=[%.5f %.5f %.5f] acceptance=%.5f (expected .2 .3 .5 / .5)\n",
        double(counts[0])/N,double(counts[1])/N,double(counts[2])/N,double(nacc)/N);
}
TEST(reject_chain_and_bonus) {
    int32_t drafts[]={1,2};
    int32_t ids[]={1,2, 1,2, 7,8};
    float neg=-INFINITY;
    float vals[]={0,neg, neg,0, neg,0};
    float q[]={1,1}; int32_t out[3]={-5,-5,-5}, n=-1;
    CHECK_EQ(accept_reject(drafts,q,nullptr,2,ids,vals,2,1,7,out,&n),RAD_OK);
    CHECK_EQ(n,2); CHECK_EQ(out[0],1); CHECK_EQ(out[1],2); CHECK_EQ(out[2],8);
    vals[2]=0;vals[3]=neg;
    CHECK_EQ(accept_reject(drafts,q,nullptr,2,ids,vals,2,1,7,out,&n),RAD_OK);
    CHECK_EQ(n,1); CHECK_EQ(out[0],1); CHECK_EQ(out[1],1);
}
TEST(reject_host_backends_exact_parity) {
    constexpr int M=128,K=7,Q=5;
    std::vector<int32_t> ids(M*K),dt(M),di(M*Q),ref(M),avx(M),scalar(M);
    std::vector<float> vals(M*K),dq(M),dp(M*Q);
    std::vector<RadSampleParams> params(M);
    for(int m=0;m<M;++m){
        for(int k=0;k<K;++k){ids[m*K+k]=100+k; vals[m*K+k]=float(((m+5)*(k+3))%13)*.17f;}
        // Draft supports some masked/absent target tokens, permuted candidate order.
        ids[m*K+6]=-1; vals[m*K+6]=-INFINITY;
        const int32_t qids[Q]={103,100,107,101,-1};
        const float q[Q]={.1f,.5f,.2f,.2f,0};
        for(int k=0;k<Q;++k){di[m*Q+k]=qids[k];dp[m*Q+k]=q[k];}
        dt[m]=qids[m%4];dq[m]=q[m%4];
        params[m].seed=1234567;params[m].pos=m+31;
        if(m%11==0)params[m].flags=RAD_SP_GREEDY;
        if(m%13==0)dt[m]=-1;
        ref[m]=avx[m]=scalar[m]=-777;
    }
    RadTensor t[]={tensor(ids.data(),RAD_I32,M,K),tensor(vals.data(),RAD_F32,M,K),
        tensor(params.data(),RAD_U32,M,sizeof(RadSampleParams)/4),tensor(dt.data(),RAD_I32,M),
        tensor(dq.data(),RAD_F32,M),tensor(dp.data(),RAD_F32,M,Q),tensor(di.data(),RAD_I32,M,Q),tensor(ref.data(),RAD_I32,M)};
    RadParam p[]={RAD_INT("M",M),RAD_INT("n_cand",K)};
    RadArgs a{};a.t=t;a.n_t=8;a.p=p;a.n_p=2;
    CHECK_EQ(ref_sample_reject(&a,nullptr),RAD_OK);
    t[7].data=scalar.data();CHECK_EQ(avx_sample_reject_sc(&a,nullptr),RAD_OK);
    t[7].data=avx.data();CHECK_EQ(avx_sample_reject_v2(&a,nullptr),RAD_OK);
    CHECK(ref==avx);CHECK(ref==scalar);
    for(int m=0;m<M;++m){
        if(params[m].flags&RAD_SP_GREEDY||dt[m]<0){CHECK_EQ(ref[m],-777);continue;}
        int32_t y; bool acc;
        CHECK_EQ(accept_reject_token(ids.data()+m*K,vals.data()+m*K,K,dt[m],dq[m],dp.data()+m*Q,
            rad_sample_uniform01(params[m].seed^RAD_SAMPLE_KEY_ACCEPT,params[m].pos),
            rad_sample_uniform01(params[m].seed^RAD_SAMPLE_KEY_RESID,params[m].pos),
            rad_sample_uniform01(params[m].seed^RAD_SAMPLE_KEY_PICK,params[m].pos),&y,&acc,di.data()+m*Q,Q),RAD_OK);
        CHECK_EQ(ref[m],y);
    }
    t[5].data=nullptr;t[6].data=nullptr;
    for(int m=0;m<M;++m)ref[m]=scalar[m]=avx[m]=-777;
    t[7].data=ref.data();CHECK_EQ(ref_sample_reject(&a,nullptr),RAD_OK);
    t[7].data=scalar.data();CHECK_EQ(avx_sample_reject_sc(&a,nullptr),RAD_OK);
    t[7].data=avx.data();CHECK_EQ(avx_sample_reject_v2(&a,nullptr),RAD_OK);
    CHECK(ref==scalar);CHECK(ref==avx);
    for(auto y:ref)CHECK_EQ(y,-777); // no complete q: preserve pre-picked token
    t[4].dtype=RAD_I32;
    CHECK_EQ(ref_sample_reject(&a,nullptr),RAD_E_DTYPE);
    CHECK_EQ(avx_sample_reject_v2(&a,nullptr),RAD_E_DTYPE);
}
}
RAD_TEST_MAIN()
