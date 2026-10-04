#ifndef CL_TARGET_OPENCL_VERSION
#define CL_TARGET_OPENCL_VERSION 120
#endif

#ifdef __APPLE__
#include <OpenCL/opencl.h>
#else
#include <CL/cl.h>
#endif

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/sha.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <unistd.h>

using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

static std::atomic<bool> g_stop{false};
static std::mutex g_printMutex;

static void onSignal(int) { g_stop.store(true); }

static std::string trim(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const auto b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

static std::string expandUser(std::string path) {
    if (!path.empty() && path[0] == '~') {
        const char* home = std::getenv("HOME");
        if (!home) throw std::runtime_error("HOME is not set; cannot expand ~");
        if (path.size() == 1) return home;
        if (path[1] == '/') return std::string(home) + path.substr(1);
    }
    return path;
}

static std::string readTextFile(const std::string& path) {
    std::ifstream in(expandUser(path), std::ios::binary);
    if (!in) throw std::runtime_error("cannot open file: " + expandUser(path));
    std::ostringstream ss;
    ss << in.rdbuf();
    return trim(ss.str());
}

static std::vector<uint8_t> hexToBytes(const std::string& hex) {
    if (hex.size() % 2) throw std::runtime_error("odd-length hex string");
    auto nibble = [](char c) -> uint8_t {
        if (c >= '0' && c <= '9') return uint8_t(c - '0');
        if (c >= 'a' && c <= 'f') return uint8_t(c - 'a' + 10);
        if (c >= 'A' && c <= 'F') return uint8_t(c - 'A' + 10);
        throw std::runtime_error("invalid hex character");
    };
    std::vector<uint8_t> out(hex.size() / 2);
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = uint8_t((nibble(hex[2*i]) << 4) | nibble(hex[2*i+1]));
    return out;
}

static std::string bytesToHex(const uint8_t* p, size_t n) {
    static constexpr char H[] = "0123456789abcdef";
    std::string s;
    s.resize(n * 2);
    for (size_t i = 0; i < n; ++i) {
        s[2*i] = H[p[i] >> 4];
        s[2*i+1] = H[p[i] & 0x0f];
    }
    return s;
}

static uint32_t readBE32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
           (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

static void writeBE32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16);
    p[2] = uint8_t(v >> 8);  p[3] = uint8_t(v);
}

static uint32_t rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32-n)); }
static uint32_t Ch(uint32_t x,uint32_t y,uint32_t z){ return (x&y) ^ (~x&z); }
static uint32_t Maj(uint32_t x,uint32_t y,uint32_t z){ return (x&y) ^ (x&z) ^ (y&z); }
static uint32_t BS0(uint32_t x){ return rotr(x,2)^rotr(x,13)^rotr(x,22); }
static uint32_t BS1(uint32_t x){ return rotr(x,6)^rotr(x,11)^rotr(x,25); }
static uint32_t SS0(uint32_t x){ return rotr(x,7)^rotr(x,18)^(x>>3); }
static uint32_t SS1(uint32_t x){ return rotr(x,17)^rotr(x,19)^(x>>10); }

static constexpr uint32_t K256[64] = {
0x428a2f98U,0x71374491U,0xb5c0fbcfU,0xe9b5dba5U,0x3956c25bU,0x59f111f1U,0x923f82a4U,0xab1c5ed5U,
0xd807aa98U,0x12835b01U,0x243185beU,0x550c7dc3U,0x72be5d74U,0x80deb1feU,0x9bdc06a7U,0xc19bf174U,
0xe49b69c1U,0xefbe4786U,0x0fc19dc6U,0x240ca1ccU,0x2de92c6fU,0x4a7484aaU,0x5cb0a9dcU,0x76f988daU,
0x983e5152U,0xa831c66dU,0xb00327c8U,0xbf597fc7U,0xc6e00bf3U,0xd5a79147U,0x06ca6351U,0x14292967U,
0x27b70a85U,0x2e1b2138U,0x4d2c6dfcU,0x53380d13U,0x650a7354U,0x766a0abbU,0x81c2c92eU,0x92722c85U,
0xa2bfe8a1U,0xa81a664bU,0xc24b8b70U,0xc76c51a3U,0xd192e819U,0xd6990624U,0xf40e3585U,0x106aa070U,
0x19a4c116U,0x1e376c08U,0x2748774cU,0x34b0bcb5U,0x391c0cb3U,0x4ed8aa4aU,0x5b9cca4fU,0x682e6ff3U,
0x748f82eeU,0x78a5636fU,0x84c87814U,0x8cc70208U,0x90befffaU,0xa4506cebU,0xbef9a3f7U,0xc67178f2U};

static void sha256Compress(std::array<uint32_t,8>& st, const uint8_t block[64]) {
    uint32_t w[64];
    for (int i=0;i<16;i++) w[i]=readBE32(block+4*i);
    for (int i=16;i<64;i++) w[i]=SS1(w[i-2])+w[i-7]+SS0(w[i-15])+w[i-16];
    uint32_t a=st[0],b=st[1],c=st[2],d=st[3],e=st[4],f=st[5],g=st[6],h=st[7];
    for(int i=0;i<64;i++){
        uint32_t t1=h+BS1(e)+Ch(e,f,g)+K256[i]+w[i];
        uint32_t t2=BS0(a)+Maj(a,b,c);
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    st[0]+=a;st[1]+=b;st[2]+=c;st[3]+=d;st[4]+=e;st[5]+=f;st[6]+=g;st[7]+=h;
}

static std::array<uint32_t,8> first64Midstate(const std::array<uint8_t,80>& h) {
    std::array<uint32_t,8> st{0x6a09e667U,0xbb67ae85U,0x3c6ef372U,0xa54ff53aU,
                              0x510e527fU,0x9b05688cU,0x1f83d9abU,0x5be0cd19U};
    sha256Compress(st, h.data());
    return st;
}

static std::array<uint8_t,32> truHash(std::array<uint8_t,80> header, uint32_t nonce) {
    header[76]=uint8_t(nonce); header[77]=uint8_t(nonce>>8);
    header[78]=uint8_t(nonce>>16); header[79]=uint8_t(nonce>>24);
    std::array<uint8_t,32> a{}, b{};
    SHA256(header.data(), header.size(), a.data());
    SHA256(a.data(), a.size(), b.data());
    uint32_t last = readBE32(b.data()+28);
    writeBE32(b.data()+28, last + 0x21E8U);
    return b;
}

static bool hashMeetsTargetLE(const std::array<uint8_t,32>& h, const std::array<uint8_t,32>& targetLE) {
    for (int i=31;i>=0;--i) {
        if (h[size_t(i)] < targetLE[size_t(i)]) return true;
        if (h[size_t(i)] > targetLE[size_t(i)]) return false;
    }
    return true;
}

struct CurlGlobal { CurlGlobal(){ if(curl_global_init(CURL_GLOBAL_DEFAULT)!=0) throw std::runtime_error("curl_global_init failed"); } ~CurlGlobal(){ curl_global_cleanup(); } };

static size_t curlWrite(char* ptr, size_t sz, size_t nm, void* userdata) {
    auto* s = static_cast<std::string*>(userdata);
    s->append(ptr, sz*nm); return sz*nm;
}

class RpcClient {
public:
    RpcClient(std::string host, int port, std::string cookie)
      : url_("http://" + std::move(host) + ":" + std::to_string(port) + "/rpc"),
        token_(readTextFile(cookie)) {}

    json call(const std::string& method, const json& params, long timeoutMs = 15000L) {
        CURL* c = curl_easy_init();
        if (!c) throw std::runtime_error("curl_easy_init failed");
        std::string body = json{{"jsonrpc","2.0"},{"id",++id_},{"method",method},{"params",params}}.dump();
        std::string response;
        struct curl_slist* hdr=nullptr;
        hdr=curl_slist_append(hdr,"Content-Type: application/json");
        const std::string auth="Authorization: Bearer "+token_;
        hdr=curl_slist_append(hdr,auth.c_str());
        curl_easy_setopt(c,CURLOPT_URL,url_.c_str());
        curl_easy_setopt(c,CURLOPT_HTTPHEADER,hdr);
        curl_easy_setopt(c,CURLOPT_POST,1L);
        curl_easy_setopt(c,CURLOPT_POSTFIELDS,body.c_str());
        curl_easy_setopt(c,CURLOPT_POSTFIELDSIZE,long(body.size()));
        curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT_MS,3000L);
        curl_easy_setopt(c,CURLOPT_TIMEOUT_MS,timeoutMs);
        curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,curlWrite);
        curl_easy_setopt(c,CURLOPT_WRITEDATA,&response);
        CURLcode rc=curl_easy_perform(c);
        long status=0; curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&status);
        curl_slist_free_all(hdr); curl_easy_cleanup(c);
        if(rc!=CURLE_OK) throw std::runtime_error(std::string("RPC transport error: ")+curl_easy_strerror(rc));
        if(status!=200) throw std::runtime_error("RPC HTTP status "+std::to_string(status)+": "+response);
        json j=json::parse(response);
        if(j.contains("error") && !j["error"].is_null()) throw std::runtime_error("RPC "+method+" error: "+j["error"].dump());
        if(!j.contains("result")) throw std::runtime_error("RPC "+method+" missing result");
        return j["result"];
    }
private:
    std::string url_, token_;
    std::atomic<uint64_t> id_{0};
};

static const char* KERNEL = R"CLC(
__constant uint K[64] = {
0x428a2f98U,0x71374491U,0xb5c0fbcfU,0xe9b5dba5U,0x3956c25bU,0x59f111f1U,0x923f82a4U,0xab1c5ed5U,
0xd807aa98U,0x12835b01U,0x243185beU,0x550c7dc3U,0x72be5d74U,0x80deb1feU,0x9bdc06a7U,0xc19bf174U,
0xe49b69c1U,0xefbe4786U,0x0fc19dc6U,0x240ca1ccU,0x2de92c6fU,0x4a7484aaU,0x5cb0a9dcU,0x76f988daU,
0x983e5152U,0xa831c66dU,0xb00327c8U,0xbf597fc7U,0xc6e00bf3U,0xd5a79147U,0x06ca6351U,0x14292967U,
0x27b70a85U,0x2e1b2138U,0x4d2c6dfcU,0x53380d13U,0x650a7354U,0x766a0abbU,0x81c2c92eU,0x92722c85U,
0xa2bfe8a1U,0xa81a664bU,0xc24b8b70U,0xc76c51a3U,0xd192e819U,0xd6990624U,0xf40e3585U,0x106aa070U,
0x19a4c116U,0x1e376c08U,0x2748774cU,0x34b0bcb5U,0x391c0cb3U,0x4ed8aa4aU,0x5b9cca4fU,0x682e6ff3U,
0x748f82eeU,0x78a5636fU,0x84c87814U,0x8cc70208U,0x90befffaU,0xa4506cebU,0xbef9a3f7U,0xc67178f2U};
inline uint R(uint x,uint n){return rotate(x,(uint)(32-n));}
inline uint ch(uint x,uint y,uint z){return (x&y)^(~x&z);}
inline uint maj(uint x,uint y,uint z){return (x&y)^(x&z)^(y&z);}
inline uint B0(uint x){return R(x,2)^R(x,13)^R(x,22);}
inline uint B1(uint x){return R(x,6)^R(x,11)^R(x,25);}
inline uint S0(uint x){return R(x,7)^R(x,18)^(x>>3);}
inline uint S1(uint x){return R(x,17)^R(x,19)^(x>>10);}
inline uint bswap32(uint x){return ((x&0xffU)<<24)|((x&0xff00U)<<8)|((x>>8)&0xff00U)|((x>>24)&0xffU);}
inline void compress(uint st[8], uint W[16]){
    uint a=st[0],b=st[1],c=st[2],d=st[3],e=st[4],f=st[5],g=st[6],h=st[7];
    #pragma unroll 64
    for(int i=0;i<64;i++){
        uint wi;
        if(i<16) wi=W[i];
        else { int j=i&15; wi=W[j]=S1(W[(i-2)&15])+W[(i-7)&15]+S0(W[(i-15)&15])+W[(i-16)&15]; }
        uint t1=h+B1(e)+ch(e,f,g)+K[i]+wi;
        uint t2=B0(a)+maj(a,b,c);
        h=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
    }
    st[0]+=a;st[1]+=b;st[2]+=c;st[3]+=d;st[4]+=e;st[5]+=f;st[6]+=g;st[7]+=h;
}
inline uchar digestByte(const uint st[8], int i){ uint w=st[i>>2]; int sh=24-8*(i&3); return (uchar)((w>>sh)&0xffU); }
__kernel void mine(
    __global const uint* mid,
    uint w0, uint w1, uint w2,
    uint startNonce, uint nonceCount,
    __global const uchar* targetLE,
    volatile __global int* foundFlag,
    __global uint* foundNonce,
    __global uchar* foundHash)
{
    uint gid=(uint)get_global_id(0);
    if(gid>=nonceCount || atomic_cmpxchg(foundFlag,0,0)!=0) return;
    uint nonce=startNonce+gid;
    uint st[8]; for(int i=0;i<8;i++) st[i]=mid[i];
    uint W[16];
    W[0]=w0;W[1]=w1;W[2]=w2;W[3]=bswap32(nonce);W[4]=0x80000000U;
    for(int i=5;i<15;i++)W[i]=0U;W[15]=0x00000280U;
    compress(st,W);
    uint s2[8]={0x6a09e667U,0xbb67ae85U,0x3c6ef372U,0xa54ff53aU,0x510e527fU,0x9b05688cU,0x1f83d9abU,0x5be0cd19U};
    for(int i=0;i<8;i++)W[i]=st[i]; W[8]=0x80000000U; for(int i=9;i<15;i++)W[i]=0U; W[15]=0x00000100U;
    compress(s2,W);
    s2[7]+=0x21E8U;
    int below=1;
    for(int i=31;i>=0;i--){ uchar h=digestByte(s2,i), t=targetLE[i]; if(h<t){below=1;break;} if(h>t){below=0;break;} }
    if(below && atomic_cmpxchg(foundFlag,0,1)==0){
        *foundNonce=nonce; for(int i=0;i<32;i++) foundHash[i]=digestByte(s2,i);
    }
}
)CLC";

static void clCheck(cl_int e,const char* what){ if(e!=CL_SUCCESS) throw std::runtime_error(std::string(what)+" failed OpenCL="+std::to_string(e)); }
static std::string clString(cl_device_id d, cl_device_info p){ size_t n=0;clGetDeviceInfo(d,p,0,nullptr,&n);std::string s(n,'\0');clGetDeviceInfo(d,p,n,s.data(),nullptr);while(!s.empty()&&s.back()=='\0')s.pop_back();return s; }

struct DeviceRef { cl_platform_id platform{}; cl_device_id device{}; int index{}; std::string name,vendor; cl_uint computeUnits{}; size_t maxWG{}; bool littleEndian=true; };

static std::vector<DeviceRef> enumerateGPUs(){
    cl_uint np=0; clCheck(clGetPlatformIDs(0,nullptr,&np),"clGetPlatformIDs");
    std::vector<cl_platform_id> ps(np); clCheck(clGetPlatformIDs(np,ps.data(),nullptr),"clGetPlatformIDs");
    std::vector<DeviceRef> out; int idx=0;
    for(auto p:ps){ cl_uint nd=0; cl_int rc=clGetDeviceIDs(p,CL_DEVICE_TYPE_GPU,0,nullptr,&nd); if(rc==CL_DEVICE_NOT_FOUND)continue; clCheck(rc,"clGetDeviceIDs"); std::vector<cl_device_id> ds(nd);clCheck(clGetDeviceIDs(p,CL_DEVICE_TYPE_GPU,nd,ds.data(),nullptr),"clGetDeviceIDs");
        for(auto d:ds){ DeviceRef r; r.platform=p;r.device=d;r.index=idx++;r.name=clString(d,CL_DEVICE_NAME);r.vendor=clString(d,CL_DEVICE_VENDOR);clGetDeviceInfo(d,CL_DEVICE_MAX_COMPUTE_UNITS,sizeof(r.computeUnits),&r.computeUnits,nullptr);clGetDeviceInfo(d,CL_DEVICE_MAX_WORK_GROUP_SIZE,sizeof(r.maxWG),&r.maxWG,nullptr);cl_bool le=CL_TRUE;clGetDeviceInfo(d,CL_DEVICE_ENDIAN_LITTLE,sizeof(le),&le,nullptr);r.littleEndian=(le==CL_TRUE);out.push_back(r); }
    } return out;
}

struct Work {
    std::array<uint8_t,80> header{};
    std::array<uint8_t,32> target{};
    std::array<uint32_t,8> mid{};
    uint32_t w0{},w1{},w2{};
    std::string candidate;
    uint64_t height{};
    std::string prev;
    uint32_t extraNonce{};
    uint64_t rewardAtoms{};
};

static Work getWork(RpcClient& rpc,const std::string& addr,uint32_t extra){
    json r=rpc.call("getblocktemplate",json{{"browserMinerAddress",addr},{"browserExtraNonce",extra}});
    if(!r.contains("browserWork")) throw std::runtime_error("Core did not return browserWork; 21e8_TRU_Miner requires the TRU 0.07.5 browserWork RPC");
    const auto& b=r["browserWork"];
    auto hh=hexToBytes(b.at("headerHex").get<std::string>()); auto tt=hexToBytes(b.at("targetLEHex").get<std::string>());
    if(hh.size()!=80||tt.size()!=32) throw std::runtime_error("Core returned malformed browserWork header/target");
    Work w; std::copy(hh.begin(),hh.end(),w.header.begin());std::copy(tt.begin(),tt.end(),w.target.begin());w.mid=first64Midstate(w.header);w.w0=readBE32(w.header.data()+64);w.w1=readBE32(w.header.data()+68);w.w2=readBE32(w.header.data()+72);w.candidate=b.at("candidate").get<std::string>();w.height=b.value("height",0ULL);w.prev=b.value("previousblockhash","");w.extraNonce=extra;w.rewardAtoms=r.value("coinbasevalue",0ULL);return w;
}

class GpuMiner {
public:
    explicit GpuMiner(const DeviceRef& d): ref_(d){
        cl_int e=0; ctx_=clCreateContext(nullptr,1,&ref_.device,nullptr,nullptr,&e);clCheck(e,"clCreateContext");
        q_=clCreateCommandQueue(ctx_,ref_.device,CL_QUEUE_PROFILING_ENABLE,&e);clCheck(e,"clCreateCommandQueue");
        const char* src=KERNEL; size_t len=std::strlen(src);prog_=clCreateProgramWithSource(ctx_,1,&src,&len,&e);clCheck(e,"clCreateProgramWithSource");
        e=clBuildProgram(prog_,1,&ref_.device,"-cl-fast-relaxed-math",nullptr,nullptr); if(e!=CL_SUCCESS){size_t n=0;clGetProgramBuildInfo(prog_,ref_.device,CL_PROGRAM_BUILD_LOG,0,nullptr,&n);std::string log(n,'\0');clGetProgramBuildInfo(prog_,ref_.device,CL_PROGRAM_BUILD_LOG,n,log.data(),nullptr);throw std::runtime_error("OpenCL build failed for "+ref_.name+":\n"+log);} kernel_=clCreateKernel(prog_,"mine",&e);clCheck(e,"clCreateKernel");
        mid_=clCreateBuffer(ctx_,CL_MEM_READ_ONLY,sizeof(uint32_t)*8,nullptr,&e);clCheck(e,"clCreateBuffer mid");target_=clCreateBuffer(ctx_,CL_MEM_READ_ONLY,32,nullptr,&e);clCheck(e,"clCreateBuffer target");flag_=clCreateBuffer(ctx_,CL_MEM_READ_WRITE,sizeof(cl_int),nullptr,&e);clCheck(e,"clCreateBuffer flag");nonce_=clCreateBuffer(ctx_,CL_MEM_READ_WRITE,sizeof(cl_uint),nullptr,&e);clCheck(e,"clCreateBuffer nonce");hash_=clCreateBuffer(ctx_,CL_MEM_READ_WRITE,32,nullptr,&e);clCheck(e,"clCreateBuffer hash");
    }
    ~GpuMiner(){ if(hash_)clReleaseMemObject(hash_);if(nonce_)clReleaseMemObject(nonce_);if(flag_)clReleaseMemObject(flag_);if(target_)clReleaseMemObject(target_);if(mid_)clReleaseMemObject(mid_);if(kernel_)clReleaseKernel(kernel_);if(prog_)clReleaseProgram(prog_);if(q_)clReleaseCommandQueue(q_);if(ctx_)clReleaseContext(ctx_); }
    const DeviceRef& ref()const{return ref_;} size_t local()const{return local_;} uint64_t batch()const{return batch_;} double lastRate()const{return lastRate_;}
    void configure(const Work& w){clCheck(clEnqueueWriteBuffer(q_,mid_,CL_TRUE,0,sizeof(uint32_t)*8,w.mid.data(),0,nullptr,nullptr),"write mid");clCheck(clEnqueueWriteBuffer(q_,target_,CL_TRUE,0,32,w.target.data(),0,nullptr,nullptr),"write target");w0_=w.w0;w1_=w.w1;w2_=w.w2;}
    void setFixed(size_t local,uint64_t batch){local_=std::min(local,ref_.maxWG);batch_=std::max<uint64_t>(batch,local_);batch_=(batch_/local_)*local_;}
    void autoTune(const Work& w,double targetMs){
        configure(w); std::vector<size_t> candidates={64,128,256,512}; double best=0; size_t bestL=std::min<size_t>(128,ref_.maxWG); const uint32_t count=4U*1024U*1024U;
        auto saved=w.target; std::array<uint8_t,32> impossible{};clCheck(clEnqueueWriteBuffer(q_,target_,CL_TRUE,0,32,impossible.data(),0,nullptr,nullptr),"write tune target");
        for(size_t l:candidates){if(l>ref_.maxWG)continue; double sec=runTimed(12345U,count,l,nullptr,nullptr);double rate=double(count)/sec;if(rate>best){best=rate;bestL=l;}}
        clCheck(clEnqueueWriteBuffer(q_,target_,CL_TRUE,0,32,saved.data(),0,nullptr,nullptr),"restore target");
        local_=bestL; uint64_t desired=uint64_t(best*(targetMs/1000.0)); desired=std::clamp<uint64_t>(desired,1ULL<<20,64ULL<<20);batch_=(desired/local_)*local_; if(batch_<local_)batch_=local_;
        std::lock_guard<std::mutex> lk(g_printMutex);std::cout<<"[AUTOTUNE] GPU "<<ref_.index<<" "<<ref_.name<<" local="<<local_<<" target-batch="<<batch_<<" estimated="<<std::fixed<<std::setprecision(2)<<(best/1e6)<<" MH/s\n";
    }
    struct Result{bool found=false;uint32_t nonce=0;std::array<uint8_t,32> hash{};uint64_t tried=0;double seconds=0;};
    Result mine(uint32_t start,uint32_t count){Result r;uint32_t n=0;std::array<uint8_t,32> h{};r.seconds=runTimed(start,count,local_,&n,&h);r.tried=count;r.found=lastFound_;r.nonce=n;r.hash=h;lastRate_=r.seconds>0?double(count)/r.seconds:0;return r;}
private:
    double runTimed(uint32_t start,uint32_t count,size_t local,uint32_t* outNonce,std::array<uint8_t,32>* outHash){
        cl_int zero=0;cl_uint zn=0;std::array<uint8_t,32> zh{};clCheck(clEnqueueWriteBuffer(q_,flag_,CL_TRUE,0,sizeof(zero),&zero,0,nullptr,nullptr),"reset flag");clCheck(clEnqueueWriteBuffer(q_,nonce_,CL_TRUE,0,sizeof(zn),&zn,0,nullptr,nullptr),"reset nonce");clCheck(clEnqueueWriteBuffer(q_,hash_,CL_TRUE,0,32,zh.data(),0,nullptr,nullptr),"reset hash");
        cl_uint s=start,c=count;int a=0;clCheck(clSetKernelArg(kernel_,a++,sizeof(cl_mem),&mid_),"arg mid");clCheck(clSetKernelArg(kernel_,a++,sizeof(cl_uint),&w0_),"arg w0");clCheck(clSetKernelArg(kernel_,a++,sizeof(cl_uint),&w1_),"arg w1");clCheck(clSetKernelArg(kernel_,a++,sizeof(cl_uint),&w2_),"arg w2");clCheck(clSetKernelArg(kernel_,a++,sizeof(cl_uint),&s),"arg start");clCheck(clSetKernelArg(kernel_,a++,sizeof(cl_uint),&c),"arg count");clCheck(clSetKernelArg(kernel_,a++,sizeof(cl_mem),&target_),"arg target");clCheck(clSetKernelArg(kernel_,a++,sizeof(cl_mem),&flag_),"arg flag");clCheck(clSetKernelArg(kernel_,a++,sizeof(cl_mem),&nonce_),"arg nonce");clCheck(clSetKernelArg(kernel_,a++,sizeof(cl_mem),&hash_),"arg hash");
        size_t global=((size_t(count)+local-1)/local)*local;cl_event ev{};clCheck(clEnqueueNDRangeKernel(q_,kernel_,1,nullptr,&global,&local,0,nullptr,&ev),"enqueue kernel");clCheck(clWaitForEvents(1,&ev),"wait kernel");cl_ulong st=0,en=0;clGetEventProfilingInfo(ev,CL_PROFILING_COMMAND_START,sizeof(st),&st,nullptr);clGetEventProfilingInfo(ev,CL_PROFILING_COMMAND_END,sizeof(en),&en,nullptr);clReleaseEvent(ev);cl_int f=0;clCheck(clEnqueueReadBuffer(q_,flag_,CL_TRUE,0,sizeof(f),&f,0,nullptr,nullptr),"read flag");lastFound_=f!=0;if(lastFound_&&outNonce&&outHash){clCheck(clEnqueueReadBuffer(q_,nonce_,CL_TRUE,0,sizeof(cl_uint),outNonce,0,nullptr,nullptr),"read nonce");clCheck(clEnqueueReadBuffer(q_,hash_,CL_TRUE,0,32,outHash->data(),0,nullptr,nullptr),"read hash");}return en>st?double(en-st)/1e9:0.000001;
    }
    DeviceRef ref_;cl_context ctx_{};cl_command_queue q_{};cl_program prog_{};cl_kernel kernel_{};cl_mem mid_{},target_{},flag_{},nonce_{},hash_{};cl_uint w0_{},w1_{},w2_{};size_t local_=128;uint64_t batch_=8ULL<<20;double lastRate_=0;bool lastFound_=false;
};

struct Options{
    std::string host="127.0.0.1";
    int port=21832;
    std::string minerAddr;
    std::string cookie;
    std::string devices="all";
    int refreshMs=2000;
    double batchMs=180.0;
    int rpcRetryMaxMs=1000;
    int balanceSeconds=10;
    bool list=false,selftest=false,noTune=false,noTelemetry=false,noHistory=false,plain=false;
    size_t local=256;
    uint64_t batch=8ULL<<20;
};

static void help(){std::cout<<R"(21e8_TRU_Miner v0.1.4
Standalone optimized OpenCL miner for TRU 0.07.4+

Usage:
  21e8_TRU_Miner --mineraddr T... [options]

Options:
  --node HOST             Core RPC host (default 127.0.0.1)
  --port PORT             Core RPC port (default 21832)
  --cookie PATH           RPC cookie (default ~/.tru/rpc-cookie-PORT)
  --mineraddr ADDRESS     TRU payout / miner-report address
  --devices all|0,1       GPU indexes (default all)
  --list-devices          List OpenCL GPUs and exit
  --refresh-ms N          Refresh canonical work every N ms (default 2000)
  --batch-ms N            Auto-tune target kernel duration (default 180)
  --no-autotune           Use --local-size and --batch-hashes
  --local-size N          Fixed OpenCL local size (default 256)
  --batch-hashes N        Fixed hashes/kernel/GPU (default 8388608)
  --no-telemetry          Disable registerminer/reportmineractivity
  --rpc-retry-max-ms N    Maximum transient RPC retry delay (default 1000)
  --balance-seconds N     Refresh payout spendable balance (default 10)
  --no-history            Skip active-chain lifetime mining history scan
  --plain                 Disable the live ANSI dashboard
  --self-test             Verify CPU + OpenCL 21E8 hashing and exit
  --help                  Show this help
)";}

static Options parse(int argc,char**argv){
    Options o;
    for(int i=1;i<argc;i++){
        std::string a=argv[i];
        auto val=[&](){if(i+1>=argc)throw std::runtime_error("missing value for "+a);return std::string(argv[++i]);};
        if(a=="--node")o.host=val();
        else if(a=="--port")o.port=std::stoi(val());
        else if(a=="--cookie")o.cookie=val();
        else if(a=="--mineraddr")o.minerAddr=val();
        else if(a=="--devices")o.devices=val();
        else if(a=="--refresh-ms")o.refreshMs=std::stoi(val());
        else if(a=="--batch-ms")o.batchMs=std::stod(val());
        else if(a=="--local-size")o.local=std::stoul(val());
        else if(a=="--batch-hashes")o.batch=std::stoull(val());
        else if(a=="--rpc-retry-max-ms")o.rpcRetryMaxMs=std::max(100,std::stoi(val()));
        else if(a=="--balance-seconds")o.balanceSeconds=std::max(1,std::stoi(val()));
        else if(a=="--list-devices")o.list=true;
        else if(a=="--self-test")o.selftest=true;
        else if(a=="--no-autotune")o.noTune=true;
        else if(a=="--no-telemetry")o.noTelemetry=true;
        else if(a=="--no-history")o.noHistory=true;
        else if(a=="--plain")o.plain=true;
        else if(a=="--help"||a=="-h"){help();std::exit(0);}
        else throw std::runtime_error("unknown option: "+a);
    }
    if(o.cookie.empty())o.cookie="~/.tru/rpc-cookie-"+std::to_string(o.port);
    return o;
}

static std::vector<int> selectDevices(const std::string&s,int n){
    std::vector<int> v;
    if(s=="all"){for(int i=0;i<n;i++)v.push_back(i);return v;}
    std::stringstream ss(s);std::string x;
    while(std::getline(ss,x,',')){
        int i=std::stoi(x);
        if(i<0||i>=n)throw std::runtime_error("GPU index out of range: "+x);
        if(std::find(v.begin(),v.end(),i)==v.end())v.push_back(i);
    }
    if(v.empty())throw std::runtime_error("no GPU selected");
    return v;
}

static std::string formatRate(double hps){
    std::ostringstream s;
    s<<std::fixed<<std::setprecision(2);
    if(hps>=1e12)s<<hps/1e12<<" TH/s";
    else if(hps>=1e9)s<<hps/1e9<<" GH/s";
    else if(hps>=1e6)s<<hps/1e6<<" MH/s";
    else if(hps>=1e3)s<<hps/1e3<<" KH/s";
    else s<<hps<<" H/s";
    return s.str();
}

static std::string formatCount(uint64_t n){
    std::ostringstream s;
    s<<std::fixed<<std::setprecision(2);
    if(n>=1000000000000ULL)s<<double(n)/1e12<<"T";
    else if(n>=1000000000ULL)s<<double(n)/1e9<<"B";
    else if(n>=1000000ULL)s<<double(n)/1e6<<"M";
    else if(n>=1000ULL)s<<double(n)/1e3<<"K";
    else s<<n;
    return s.str();
}

static std::string formatUptime(double sec){
    uint64_t s=uint64_t(sec);
    uint64_t h=s/3600;s%=3600;uint64_t m=s/60;s%=60;
    std::ostringstream o;
    if(h)o<<h<<"h ";
    if(h||m)o<<m<<"m ";
    o<<s<<"s";
    return o.str();
}

static std::string shortText(const std::string& s,size_t n){
    if(s.size()<=n)return s;
    if(n<4)return s.substr(0,n);
    return s.substr(0,n-3)+"...";
}

static std::string clockStamp(){
    std::time_t t=std::time(nullptr);
    std::tm tm{};
    localtime_r(&t,&tm);
    char b[16]{};
    std::strftime(b,sizeof(b),"%H:%M:%S",&tm);
    return b;
}

static std::string formatTruAtoms(uint64_t atoms){
    const uint64_t whole=atoms/100000000ULL;
    const uint64_t frac=atoms%100000000ULL;
    std::ostringstream o;
    o<<whole<<"."<<std::setw(8)<<std::setfill('0')<<frac;
    return o.str();
}

static std::string formatTruEstimate(uint64_t blocks,uint64_t perBlockAtoms){
    long double tru=(static_cast<long double>(blocks)*static_cast<long double>(perBlockAtoms))/100000000.0L;
    std::ostringstream o;
    o<<std::fixed<<std::setprecision(8)<<tru;
    return o.str();
}

// Dashboard-only copy of TRU's current subsidy schedule. Core remains authoritative
// for mining via getblocktemplate.coinbasevalue; this is used only to split the
// displayed candidate into subsidy + fees.
static uint64_t displaySubsidyForHeight(uint64_t height){
    uint64_t subsidy=50ULL*100000000ULL;
    if(height==0)return subsidy;
    uint64_t halvings=(height-1ULL)/210000ULL;
    while(halvings-- && subsidy)subsidy/=2ULL;
    return subsidy;
}

static uint64_t jsonTruAmountToAtoms(const json& v){
    long double amount=0.0L;
    if(v.is_number_float())amount=v.get<long double>();
    else if(v.is_number_integer())amount=static_cast<long double>(v.get<int64_t>());
    else if(v.is_number_unsigned())amount=static_cast<long double>(v.get<uint64_t>());
    else if(v.is_string())amount=std::stold(v.get<std::string>());
    else throw std::runtime_error("unsupported TRU amount type in history RPC");
    if(amount<0.0L)throw std::runtime_error("negative TRU amount in history RPC");
    const long double atoms=amount*100000000.0L;
    if(atoms>static_cast<long double>(std::numeric_limits<uint64_t>::max()))
        throw std::runtime_error("TRU amount overflow in history RPC");
    return static_cast<uint64_t>(std::llround(atoms));
}

static std::string unixClockStamp(uint64_t timestamp){
    std::time_t t=static_cast<std::time_t>(timestamp);
    std::tm tm{};
    localtime_r(&t,&tm);
    char b[24]{};
    std::strftime(b,sizeof(b),"%m-%d %H:%M",&tm);
    return b;
}

static bool containsText(const std::string& haystack,const std::string& needle){
    return haystack.find(needle)!=std::string::npos;
}

static bool retryableRpcError(const std::string& e){
    return containsText(e,"template preflight busy; retry") ||
           containsText(e,"template parent changed; retry") ||
           containsText(e,"retry after checking tip/time") ||
           containsText(e,"RPC HTTP status 429") ||
           containsText(e,"RPC HTTP status 503") ||
           containsText(e,"RPC transport error") ||
           containsText(e,"Connection reset") ||
           containsText(e,"Could not connect") ||
           containsText(e,"Timeout was reached") ||
           containsText(e,"Recv failure") ||
           containsText(e,"Send failure");
}

static void sleepStopAware(int ms){
    const int slice=50;
    for(int waited=0;waited<ms && !g_stop.load();waited+=slice)
        std::this_thread::sleep_for(std::chrono::milliseconds(std::min(slice,ms-waited)));
}

static void pushEvent(std::deque<std::string>& events,const std::string& message){
    events.push_front(clockStamp()+"  "+message);
    while(events.size()>5)events.pop_back();
}

static std::string bar(double value,double maxValue,size_t width=22){
    double ratio=(maxValue>0)?std::max(0.0,std::min(1.0,value/maxValue)):0.0;
    size_t filled=size_t(ratio*double(width)+0.5);
    std::string out="[";
    out.append(filled,'#');
    out.append(width-filled,'-');
    out+="]";
    return out;
}

struct FoundBlock{
    uint64_t height=0;
    std::string hash;
    uint64_t rewardAtoms=0;
    std::string time;
};

struct HistoryBlock{
    uint64_t height=0;
    std::string blockHash;
    std::string txid;
    uint64_t rewardAtoms=0;
    uint64_t timestamp=0;
    uint64_t confirmations=0;
    bool mature=false;
};

struct DashboardState{
    uint64_t height=0;          // current candidate/work height once mining starts
    uint64_t tipHeight=0;       // authoritative active-chain tip height
    uint32_t extra=0;
    uint64_t totalHashes=0;
    double avgRate=0.0;
    double coreRate=0.0;
    bool registered=false;
    bool registrationKnown=false;
    bool telemetryOk=false;
    bool balanceKnown=false;
    bool historyKnown=false;
    bool historyRpcAvailable=true;
    bool historyTruncated=false;
    uint64_t historyRows=0;
    uint64_t lifetimeBlocks=0;
    uint64_t lifetimeMinedAtoms=0;
    uint64_t lifetimeImmatureAtoms=0;
    uint64_t telemetryReports=0;
    uint64_t sessionAccepted=0;
    uint64_t sessionRejected=0;
    uint64_t sessionRewardAtoms=0;
    uint64_t coreBlocks=0;
    uint64_t payoutBalanceAtoms=0;
    uint64_t currentRewardAtoms=0;
    uint64_t rpcRetries=0;
    uint64_t consecutiveRpcRetries=0;
    std::string coreVersion="unknown";
    std::string lastSubmit="none";
    std::string coreLink="ONLINE";
    std::string lastRpcError;
    std::deque<FoundBlock> foundBlocks;
    std::vector<HistoryBlock> miningHistory;
    std::deque<std::string> events;
};

static void recomputeHistoryMaturity(DashboardState& st,uint64_t tipHeight){
    if(!st.historyKnown)return;
    st.lifetimeImmatureAtoms=0;
    for(auto& b:st.miningHistory){
        b.confirmations=(tipHeight>=b.height)?(tipHeight-b.height+1ULL):0ULL;
        b.mature=b.confirmations>=100ULL;
        if(!b.mature)st.lifetimeImmatureAtoms+=b.rewardAtoms;
    }
}

static void loadMiningHistory(RpcClient& rpc,const std::string& address,DashboardState& st){
    // Address-history is intentionally a one-time startup scan and can walk the
    // active chain on older Core builds, so give it more time than normal RPCs.
    json rows=rpc.call("getaddresstransactions",json{{"address",address},{"count",500}},60000L);
    if(!rows.is_array())throw std::runtime_error("getaddresstransactions returned non-array result");

    std::vector<HistoryBlock> found;
    uint64_t totalAtoms=0;
    for(const auto& row:rows){
        if(!row.is_object())continue;
        if(row.value("type",std::string())!="Received")continue;
        if(row.value("address",std::string())!="Mining Reward")continue;
        if(row.value("asset",std::string("TRU"))!="TRU")continue;
        if(!row.contains("amount"))continue;

        HistoryBlock b;
        b.height=row.value("blockHeight",0ULL);
        b.txid=row.value("txid",std::string());
        b.timestamp=row.value("timestamp",0ULL);
        b.confirmations=row.value("confirmations",0ULL);
        b.rewardAtoms=jsonTruAmountToAtoms(row["amount"]);
        b.mature=b.confirmations>=100ULL;
        totalAtoms+=b.rewardAtoms;
        found.push_back(std::move(b));
    }

    std::sort(found.begin(),found.end(),[](const HistoryBlock& a,const HistoryBlock& b){
        if(a.height!=b.height)return a.height>b.height;
        return a.txid>b.txid;
    });

    // Enrich only the few dashboard-visible rows with the canonical block hash.
    // Lifetime accounting itself comes from the active-chain address history.
    for(size_t i=0;i<std::min<size_t>(found.size(),4);++i){
        try{
            auto block=rpc.call("getblockbyheight",json{{"height",found[i].height}});
            found[i].blockHash=block.value("hash",std::string());
        }catch(...){ }
    }

    st.historyRows=rows.size();
    st.historyTruncated=rows.size()>=500;
    st.miningHistory=std::move(found);
    st.lifetimeBlocks=st.miningHistory.size();
    st.lifetimeMinedAtoms=totalAtoms;
    st.historyKnown=true;
    recomputeHistoryMaturity(st,st.tipHeight);
}

struct HistoryScanResult {
    bool ok=false;
    bool rpcAvailable=true;
    std::string error;
    uint64_t rows=0;
    bool truncated=false;
    uint64_t lifetimeBlocks=0;
    uint64_t lifetimeMinedAtoms=0;
    std::vector<HistoryBlock> miningHistory;
};

static HistoryScanResult scanMiningHistoryBackground(const std::string& host,
                                                     int port,
                                                     const std::string& cookie,
                                                     const std::string& address,
                                                     uint64_t tipHeight){
    HistoryScanResult out;
    try{
        RpcClient historyRpc(host,port,cookie);
        DashboardState tmp;
        tmp.tipHeight=tipHeight;
        loadMiningHistory(historyRpc,address,tmp);
        out.ok=true;
        out.rows=tmp.historyRows;
        out.truncated=tmp.historyTruncated;
        out.lifetimeBlocks=tmp.lifetimeBlocks;
        out.lifetimeMinedAtoms=tmp.lifetimeMinedAtoms;
        out.miningHistory=std::move(tmp.miningHistory);
    }catch(const std::exception& e){
        out.ok=false;
        out.rpcAvailable=false;
        out.error=e.what();
    }catch(...){
        out.ok=false;
        out.rpcAvailable=false;
        out.error="unknown history scan failure";
    }
    return out;
}

static void mergeSessionBlocksIntoHistory(DashboardState& st){
    if(!st.historyKnown)return;
    for(const auto& rec:st.foundBlocks){
        bool already=false;
        for(const auto& hb:st.miningHistory){
            if((!rec.hash.empty() && hb.blockHash==rec.hash) || hb.height==rec.height){
                already=true;
                break;
            }
        }
        if(already)continue;
        HistoryBlock hb;
        hb.height=rec.height;
        hb.blockHash=rec.hash;
        hb.rewardAtoms=rec.rewardAtoms;
        hb.timestamp=static_cast<uint64_t>(std::time(nullptr));
        hb.confirmations=(st.tipHeight>=hb.height)?(st.tipHeight-hb.height+1ULL):1ULL;
        hb.mature=hb.confirmations>=100ULL;
        st.miningHistory.push_back(std::move(hb));
        ++st.lifetimeBlocks;
        st.lifetimeMinedAtoms+=rec.rewardAtoms;
    }
    std::sort(st.miningHistory.begin(),st.miningHistory.end(),[](const HistoryBlock& a,const HistoryBlock& b){
        if(a.height!=b.height)return a.height>b.height;
        return a.blockHash>b.blockHash;
    });
    recomputeHistoryMaturity(st,st.tipHeight);
}

class TerminalGuard{
public:
    explicit TerminalGuard(bool enabled):enabled_(enabled){
        if(enabled_){std::cout<<"\033[?25l\033[2J\033[H"<<std::flush;}
    }
    ~TerminalGuard(){
        if(enabled_){std::cout<<"\033[?25h\033[0m\n"<<std::flush;}
    }
private:
    bool enabled_;
};

static void renderDashboard(const Options& opt,
                            const std::vector<std::unique_ptr<GpuMiner>>& miners,
                            const DashboardState& st,
                            Clock::time_point started,
                            Clock::time_point lastReport){
    const char* R="\033[0m";
    const char* B="\033[1m";
    const char* DIM="\033[2m";
    const char* CY="\033[96m";
    const char* BL="\033[94m";
    const char* GR="\033[92m";
    const char* YE="\033[93m";
    const char* MA="\033[95m";
    const char* RD="\033[91m";
    const bool ui=!opt.plain && ::isatty(STDOUT_FILENO);
    if(!ui)return;

    double nowRate=0.0,maxGpu=1.0;
    for(const auto& m:miners){nowRate+=m->lastRate();maxGpu=std::max(maxGpu,m->lastRate());}
    const double up=std::chrono::duration<double>(Clock::now()-started).count();
    const double sinceReport=std::chrono::duration<double>(Clock::now()-lastReport).count();
    const std::string linkColor=st.coreLink=="ONLINE"?GR:(st.coreLink=="BUSY"?YE:RD);
    const std::string currentReward=st.currentRewardAtoms?formatTruAtoms(st.currentRewardAtoms):"--";
    const uint64_t currentSubsidy=(st.currentRewardAtoms && st.height)?displaySubsidyForHeight(st.height):0ULL;
    const uint64_t currentFees=(st.currentRewardAtoms>=currentSubsidy)?(st.currentRewardAtoms-currentSubsidy):0ULL;
    const std::string coreRewardEstimate=st.currentRewardAtoms?formatTruEstimate(st.coreBlocks,st.currentRewardAtoms):"--";
    const std::string spendable=st.balanceKnown?formatTruAtoms(st.payoutBalanceAtoms):"--";
    const uint64_t lifetimeMatured=(st.lifetimeMinedAtoms>=st.lifetimeImmatureAtoms)?(st.lifetimeMinedAtoms-st.lifetimeImmatureAtoms):0ULL;
    const HistoryBlock* nextMaturity=nullptr;
    uint64_t nextMaturityConf=0;
    if(st.historyKnown){
        for(const auto& b:st.miningHistory){
            const uint64_t conf=(st.tipHeight>=b.height)?(st.tipHeight-b.height+1ULL):b.confirmations;
            if(conf<100ULL && (!nextMaturity || conf>nextMaturityConf)){
                nextMaturity=&b;
                nextMaturityConf=conf;
            }
        }
    }

    std::ostringstream o;
    o<<"\033[H\033[2J";
    o<<CY<<B<<"+==============================================================================================+\n";
    o<<"|                         21E8  TRU  GPU  MINER  v0.1.4                                      |\n";
    o<<"|                    SHA256d(header80) + 0x21E8  //  TRU POWER                            |\n";
    o<<"+==============================================================================================+"<<R<<"\n";
    o<<BL<<"  CORE "<<R<<opt.host<<":"<<opt.port
     <<"   v"<<st.coreVersion
     <<"   TIP "<<B<<st.tipHeight<<R
     <<"   WORK "<<B<<st.height<<R<<" #"<<st.extra
     <<"   LINK "<<linkColor<<B<<st.coreLink<<R<<"\n";
    o<<BL<<"  PAYOUT "<<R<<opt.minerAddr<<"\n";
    o<<BL<<"  UPTIME "<<R<<formatUptime(up)
     <<"   SESSION HASHES "<<formatCount(st.totalHashes)
     <<"   RPC RETRIES "<<(st.rpcRetries?std::string(YE)+std::to_string(st.rpcRetries)+R:std::string(GR)+"0"+R)<<"\n";
    if(st.consecutiveRpcRetries){
        o<<YE<<"  CORE NOTE "<<R<<shortText(st.lastRpcError,82)<<"\n";
    }
    o<<"\n";

    o<<CY<<B<<"  [ HASH ENGINE ]\n"<<R;
    o<<"  LIVE  "<<YE<<B<<std::setw(12)<<formatRate(nowRate)<<R
     <<"    SESSION AVG  "<<std::setw(12)<<formatRate(st.avgRate)
     <<"    CORE VIEW  "<<std::setw(12)<<formatRate(st.coreRate)<<"\n";
    for(const auto& m:miners){
        o<<"  GPU"<<m->ref().index<<"  "<<std::left<<std::setw(30)<<shortText(m->ref().name,30)<<std::right
         <<" "<<std::setw(12)<<formatRate(m->lastRate())<<" "<<GR<<bar(m->lastRate(),maxGpu,24)<<R
         <<"  WG "<<std::setw(4)<<m->local()<<"  BATCH "<<formatCount(m->batch())<<"\n";
    }
    o<<"\n";

    o<<CY<<B<<"  [ BLOCK VAULT // PAYOUT HISTORY ]\n"<<R;
    if(st.historyKnown){
        o<<"  LIFETIME BLOCKS    "<<GR<<B<<st.lifetimeBlocks<<R
         <<"      THIS RUN  "<<GR<<st.sessionAccepted<<R
         <<"      CORE STAT  "<<BL<<st.coreBlocks<<R
         <<"      REJECTED  "<<(st.sessionRejected?std::string(RD)+std::to_string(st.sessionRejected)+R:std::string(GR)+"0"+R)<<"\n";
        o<<"  LIFETIME MINED     "<<GR<<B<<formatTruAtoms(st.lifetimeMinedAtoms)<<" TRU"<<R
         <<"      MATURED MINED  "<<formatTruAtoms(lifetimeMatured)<<" TRU\n";
        o<<"  IMMATURE REWARDS   "<<YE<<formatTruAtoms(st.lifetimeImmatureAtoms)<<" TRU"<<R
         <<"      PAYOUT SPENDABLE  "<<(st.balanceKnown?std::string(GR):std::string(YE))<<spendable<<" TRU"<<R<<"\n";
        o<<"  SESSION EARNED     "<<GR<<formatTruAtoms(st.sessionRewardAtoms)<<" TRU"<<R;
        if(nextMaturity){
            const uint64_t left=100ULL-nextMaturityConf;
            o<<"      NEXT MATURITY   #"<<nextMaturity->height<<" in "<<YE<<left<<" block"<<(left==1?"":"s")<<R
             <<"  +"<<formatTruAtoms(nextMaturity->rewardAtoms)<<" TRU";
        }else{
            o<<"      NEXT MATURITY   "<<GR<<"none pending"<<R;
        }
        o<<"\n";
    }else{
        o<<"  CORE BLOCKS FOUND  "<<GR<<B<<st.coreBlocks<<R
         <<"      THIS RUN  "<<GR<<st.sessionAccepted<<R
         <<"      REJECTED  "<<(st.sessionRejected?std::string(RD)+std::to_string(st.sessionRejected)+R:std::string(GR)+"0"+R)<<"\n";
        o<<"  HISTORY            "<<(st.historyRpcAvailable?std::string(YE)+"SCANNING/UNKNOWN"+R:std::string(YE)+"UNAVAILABLE"+R)
         <<"      FALLBACK VALUE*  "<<MA<<coreRewardEstimate<<" TRU"<<R<<"\n";
        o<<"  SESSION EARNED     "<<GR<<B<<formatTruAtoms(st.sessionRewardAtoms)<<" TRU"<<R
         <<"      PAYOUT SPENDABLE  "<<(st.balanceKnown?std::string(GR):std::string(YE))<<spendable<<" TRU"<<R<<"\n";
    }
    o<<"  CURRENT WORK       subsidy "<<GR<<(currentSubsidy?formatTruAtoms(currentSubsidy):std::string("--"))<<" TRU"<<R
     <<"   fees "<<YE<<(st.currentRewardAtoms?formatTruAtoms(currentFees):std::string("--"))<<" TRU"<<R
     <<"   candidate "<<MA<<currentReward<<" TRU"<<R<<"\n";
    if(st.historyKnown){
        o<<DIM<<"  Active-chain mining rewards are exact from Core address history. Spendable excludes immature/spent outputs."<<R<<"\n";
        if(st.historyTruncated)o<<YE<<"  NOTE: address history hit Core's 500-row cap; lifetime totals may be partial."<<R<<"\n";
        else o<<DIM<<"  History rows scanned: "<<st.historyRows<<"   coinbase maturity: 100 confirmations"<<R<<"\n";
    }else{
        o<<DIM<<"  * fallback estimate = Core telemetry blocks x current candidate value; not historical accounting."<<R<<"\n";
        o<<DIM<<"    Spendable balance comes from Core getbalance and excludes immature coinbase outputs."<<R<<"\n";
    }

    o<<"  RECENT MINED BLOCKS\n";
    if(st.historyKnown && !st.miningHistory.empty()){
        size_t shown=0;
        for(const auto& b:st.miningHistory){
            const uint64_t conf=(st.tipHeight>=b.height)?(st.tipHeight-b.height+1ULL):b.confirmations;
            const bool mature=conf>=100ULL;
            const std::string ref=!b.blockHash.empty()?b.blockHash:b.txid;
            o<<"    #"<<B<<b.height<<R<<"  "<<YE<<formatTruAtoms(b.rewardAtoms)<<" TRU"<<R
             <<"  "<<(mature?std::string(GR)+"MATURE"+R:std::string(YE)+"IMMATURE"+R)
             <<"  "<<conf<<"/100 conf"
             <<"  "<<(b.timestamp?unixClockStamp(b.timestamp):std::string("--"))
             <<"  "<<shortText(ref,22)<<"\n";
            if(++shown>=4)break;
        }
        for(;shown<4;++shown)o<<"\n";
    }else if(!st.foundBlocks.empty()){
        size_t shown=0;
        for(const auto& b:st.foundBlocks){
            o<<"    "<<GR<<b.time<<R<<"  #"<<B<<b.height<<R
             <<"  "<<YE<<formatTruAtoms(b.rewardAtoms)<<" TRU"<<R
             <<"  "<<shortText(b.hash,28)<<"\n";
            if(++shown>=4)break;
        }
        for(;shown<4;++shown)o<<"\n";
    }else{
        o<<DIM<<"    none recorded yet"<<R<<"\n\n\n\n";
    }
    o<<"\n";

    o<<CY<<B<<"  [ CORE TELEMETRY ]\n"<<R;
    o<<"  registerminer       "<<(st.registrationKnown?(st.registered?std::string(GR)+"REGISTERED"+R:std::string(RD)+"NOT REGISTERED"+R):std::string(YE)+"UNKNOWN"+R)<<"\n";
    o<<"  reportmineractivity "<<(opt.noTelemetry?std::string(YE)+"DISABLED"+R:(st.telemetryOk?std::string(GR)+"REPORTING"+R:std::string(YE)+"WAITING"+R))
     <<"   reports "<<st.telemetryReports;
    if(st.telemetryReports)o<<"   last "<<std::fixed<<std::setprecision(1)<<sinceReport<<"s ago";
    o<<"\n";
    o<<"  Core miner rate     "<<formatRate(st.coreRate)<<"   Core blocks credited "<<st.coreBlocks
     <<"   Balance RPC "<<(st.balanceKnown?std::string(GR)+"OK"+R:std::string(YE)+"WAITING"+R)<<"\n";
    o<<"  History RPC         "<<(st.historyKnown?std::string(GR)+"OK"+R:(st.historyRpcAvailable?std::string(YE)+"WAITING"+R:std::string(YE)+"FALLBACK"+R));
    if(st.historyKnown)o<<"   address rows "<<st.historyRows<<"   mining rewards "<<st.lifetimeBlocks;
    o<<"\n";
    o<<"\n";

    o<<CY<<B<<"  [ EVENT STREAM ]\n"<<R;
    if(st.events.empty())o<<"  "<<MA<<"* hashing... waiting for something exciting"<<R<<"\n";
    else for(const auto& e:st.events)o<<"  "<<e<<"\n";
    for(size_t i=st.events.size();i<5;i++)o<<"\n";

    o<<CY<<B<<"+==============================================================================================+"<<R<<"\n";
    o<<"  "<<MA<<"21E8 ENGINE"<<R<<"  "<<GR<<"HASHING"<<R
     <<"   |   transient Core busy/reconnect errors auto-retry   |   Ctrl+C graceful stop\n";
    std::lock_guard<std::mutex> lk(g_printMutex);
    std::cout<<o.str()<<std::flush;
}

static void printPlainStatus(const Work& work,uint64_t totalHashes,double avgRate,
                             const std::vector<std::unique_ptr<GpuMiner>>& miners){
    std::lock_guard<std::mutex>lk(g_printMutex);
    std::cout<<"height="<<work.height<<" extra="<<work.extraNonce<<" total="<<totalHashes
             <<" avg="<<std::fixed<<std::setprecision(2)<<avgRate/1e6<<" MH/s";
    for(const auto& m:miners)std::cout<<" | GPU"<<m->ref().index<<" "<<m->lastRate()/1e6<<" MH/s";
    std::cout<<"\n";
}

int main(int argc,char**argv){
    try{
        std::signal(SIGINT,onSignal);
        std::signal(SIGTERM,onSignal);
        CurlGlobal curl;
        Options opt=parse(argc,argv);
        auto refs=enumerateGPUs();
        if(refs.empty())throw std::runtime_error("no OpenCL GPU devices found");
        if(opt.list){for(auto&r:refs)std::cout<<"["<<r.index<<"] "<<r.vendor<<" | "<<r.name<<" | CUs="<<r.computeUnits<<" | maxWG="<<r.maxWG<<"\n";return 0;}
        auto selected=selectDevices(opt.devices,int(refs.size()));
        std::vector<std::unique_ptr<GpuMiner>> miners;
        for(int i:selected){
            if(!refs[size_t(i)].littleEndian)throw std::runtime_error("big-endian OpenCL devices are not supported");
            miners.emplace_back(std::make_unique<GpuMiner>(refs[size_t(i)]));
        }

        const bool dashboard=!opt.plain && ::isatty(STDOUT_FILENO);
        TerminalGuard terminal(dashboard);
        if(!dashboard){
            std::cout<<"21e8_TRU_Miner v0.1.4\n"
                     <<"TRUHash: SHA256d(header80) + 0x21E8\n"
                     <<"Backend: OpenCL midstate / rolling W[16]\n";
            for(auto&m:miners)std::cout<<"GPU "<<m->ref().index<<": "<<m->ref().vendor<<" "<<m->ref().name<<"\n";
        }

        if(opt.selftest){
            Work w;
            for(size_t i=0;i<80;i++)w.header[i]=uint8_t(i*37U+11U);
            w.mid=first64Midstate(w.header);w.w0=readBE32(w.header.data()+64);w.w1=readBE32(w.header.data()+68);w.w2=readBE32(w.header.data()+72);w.target.fill(0xff);
            const uint32_t testNonce=0x12345678U;
            auto cpu=truHash(w.header,testNonce);
            for(auto&m:miners){
                m->configure(w);m->setFixed(std::min<size_t>(64,m->ref().maxWG),64);
                auto r=m->mine(testNonce,1);
                if(!r.found||r.nonce!=testNonce||r.hash!=cpu)throw std::runtime_error("self-test mismatch on GPU "+std::to_string(m->ref().index));
                std::cout<<"SELFTEST GPU "<<m->ref().index<<" PASS hash="<<bytesToHex(cpu.data(),cpu.size())<<"\n";
            }
            std::cout<<"SELFTEST=PASS\n";
            return 0;
        }

        if(opt.minerAddr.empty())throw std::runtime_error("--mineraddr is required");
        RpcClient rpc(opt.host,opt.port,opt.cookie);
        DashboardState st;
        auto start=Clock::now(),lastReport=start;
        auto lastBalance=start-std::chrono::seconds(opt.balanceSeconds);

        auto retryDelay=[&](uint64_t attempt){
            uint64_t step=100ULL;
            for(uint64_t i=1;i<attempt && step<uint64_t(opt.rpcRetryMaxMs);++i)step=std::min<uint64_t>(step*2ULL,uint64_t(opt.rpcRetryMaxMs));
            return int(std::min<uint64_t>(step,uint64_t(opt.rpcRetryMaxMs)));
        };

        auto noteRetry=[&](const std::string& what,const std::string& message,uint64_t attempt){
            ++st.rpcRetries;
            st.consecutiveRpcRetries=attempt;
            st.coreLink=containsText(message,"preflight busy")?"BUSY":"RECONNECT";
            st.lastRpcError=what+": "+shortText(message,72);
            if(attempt==1 || attempt%5==0)
                pushEvent(st.events,what+" retry #"+std::to_string(attempt)+": "+shortText(message,44));
            if(dashboard)renderDashboard(opt,miners,st,start,lastReport);
        };

        auto rpcWithRetry=[&](const std::string& method,const json& params,json& out)->bool{
            uint64_t attempt=0;
            while(!g_stop.load()){
                try{
                    out=rpc.call(method,params);
                    if(attempt){
                        pushEvent(st.events,method+" recovered after "+std::to_string(attempt)+(attempt==1?" retry":" retries"));
                    }
                    st.coreLink="ONLINE";
                    st.consecutiveRpcRetries=0;
                    st.lastRpcError.clear();
                    return true;
                }catch(const std::exception& e){
                    const std::string msg=e.what();
                    if(!retryableRpcError(msg))throw;
                    ++attempt;
                    noteRetry(method,msg,attempt);
                    sleepStopAware(retryDelay(attempt));
                }
            }
            return false;
        };

        json info;
        if(!rpcWithRetry("getinfo",json::object(),info))return 0;
        st.coreVersion=info.value("version",std::string("unknown"));
        st.height=info.value("blocks",0ULL);
        st.tipHeight=st.height;
        pushEvent(st.events,"Connected to TRU Core v"+st.coreVersion+" at "+opt.host+":"+std::to_string(opt.port));

        if(!opt.noTelemetry){
            try{
                auto reg=rpc.call("registerminer",json{{"minerAddress",opt.minerAddr}});
                st.registrationKnown=true;
                st.registered=reg.value("success",true);
                pushEvent(st.events,st.registered?"Core miner registration accepted":"Core miner registration returned false");
            }catch(const std::exception& e){
                st.registrationKnown=true;
                st.registered=false;
                pushEvent(st.events,std::string("registerminer unavailable: ")+shortText(e.what(),54));
            }
        }

        // Prime Core-attributed block count immediately instead of waiting for
        // the first 10-second telemetry report.
        try{
            auto ms=rpc.call("getminerstatus",json{{"minerAddress",opt.minerAddr}});
            st.registrationKnown=true;
            st.registered=ms.value("isRegistered",st.registered);
            st.coreRate=ms.value("currentHashRate",st.coreRate);
            st.coreBlocks=ms.value("blocksMined",st.coreBlocks);
        }catch(...){ }

        bool balanceRpcAvailable=true;
        try{
            auto bal=rpc.call("getbalance",json{{"address",opt.minerAddr}});
            st.payoutBalanceAtoms=bal.value("atoms",0ULL);
            st.balanceKnown=true;
            lastBalance=Clock::now();
        }catch(const std::exception& e){
            const std::string msg=e.what();
            if(!retryableRpcError(msg)){
                balanceRpcAvailable=false;
                pushEvent(st.events,"getbalance unavailable; spendable display disabled");
            }
        }

        std::future<HistoryScanResult> historyFuture;
        bool historyFutureActive=false;
        bool historyScanQueued=!opt.noHistory;
        if(historyScanQueued){
            // v0.1.4: lifetime history is deliberately asynchronous, and it is
            // launched only AFTER the first work fetch + GPU autotune.  Older
            // Core builds can walk much of the active chain for
            // getaddresstransactions; mining always gets priority at startup.
            pushEvent(st.events,"Payout history scan queued; mining startup has priority");
        }else{
            st.historyRpcAvailable=false;
            pushEvent(st.events,"Lifetime history scan disabled by --no-history");
        }

        auto startHistory=[&](){
            if(!historyScanQueued || historyFutureActive)return;
            const uint64_t historyTip=st.tipHeight;
            historyFuture=std::async(std::launch::async,[host=opt.host,port=opt.port,cookie=opt.cookie,address=opt.minerAddr,historyTip]{
                return scanMiningHistoryBackground(host,port,cookie,address,historyTip);
            });
            historyFutureActive=true;
            historyScanQueued=false;
            pushEvent(st.events,"Payout history scan running in background");
        };

        auto pollHistory=[&](){
            if(!historyFutureActive)return;
            if(historyFuture.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
            HistoryScanResult hr=historyFuture.get();
            historyFutureActive=false;
            if(hr.ok){
                st.historyRows=hr.rows;
                st.historyTruncated=hr.truncated;
                st.miningHistory=std::move(hr.miningHistory);
                st.lifetimeBlocks=hr.lifetimeBlocks;
                st.lifetimeMinedAtoms=hr.lifetimeMinedAtoms;
                st.historyKnown=true;
                st.historyRpcAvailable=true;
                recomputeHistoryMaturity(st,st.tipHeight);
                // A block may have been accepted while the background scan was
                // still looking at an older chain snapshot.  Merge this session's
                // accepted records so the vault never loses a newly mined block.
                mergeSessionBlocksIntoHistory(st);
                pushEvent(st.events,"Payout history loaded: "+std::to_string(st.lifetimeBlocks)+" mined blocks, "+formatTruAtoms(st.lifetimeMinedAtoms)+" TRU lifetime");
            }else{
                st.historyKnown=false;
                st.historyRpcAvailable=false;
                pushEvent(st.events,"History RPC unavailable; telemetry fallback active: "+shortText(hr.error,34));
            }
        };

        auto fetchWork=[&](uint32_t extra,Work& out)->bool{
            uint64_t attempt=0;
            while(!g_stop.load()){
                try{
                    out=getWork(rpc,opt.minerAddr,extra);
                    st.currentRewardAtoms=out.rewardAtoms;
                    if(attempt){
                        pushEvent(st.events,"Mining work recovered after "+std::to_string(attempt)+(attempt==1?" retry":" retries"));
                    }
                    st.coreLink="ONLINE";
                    st.consecutiveRpcRetries=0;
                    st.lastRpcError.clear();
                    return true;
                }catch(const std::exception& e){
                    const std::string msg=e.what();
                    if(!retryableRpcError(msg))throw;
                    ++attempt;
                    noteRetry("getblocktemplate",msg,attempt);
                    sleepStopAware(retryDelay(attempt));
                }
            }
            return false;
        };

        uint32_t extra=0;
        Work tune;
        if(!fetchWork(extra,tune))return 0;
        pollHistory();
        for(auto&m:miners){
            if(opt.noTune){m->configure(tune);m->setFixed(opt.local,opt.batch);}
            else m->autoTune(tune,opt.batchMs);
        }
        pushEvent(st.events,"GPU autotune complete; mining started");
        startHistory();

        uint64_t totalHashes=0,reportBase=0;
        pollHistory();
        renderDashboard(opt,miners,st,start,lastReport);

        while(!g_stop.load()){
            pollHistory();
            Work work;
            if(!fetchWork(extra,work))break;
            pollHistory();
            if(extra>=uint32_t(std::numeric_limits<int>::max()))extra=0;else ++extra;
            st.height=work.height;st.tipHeight=(work.height>0?work.height-1ULL:st.tipHeight);st.extra=work.extraNonce;st.currentRewardAtoms=work.rewardAtoms;
            recomputeHistoryMaturity(st,st.tipHeight);
            for(auto&m:miners)m->configure(work);

            std::atomic<uint64_t> cursor{0};
            std::atomic<bool> found{false};
            std::atomic<uint32_t> winningNonce{0};
            std::array<uint8_t,32> winningHash{};
            std::mutex winMx;
            std::vector<uint64_t> deviceHashes(miners.size(),0);
            auto deadline=Clock::now()+std::chrono::milliseconds(opt.refreshMs);
            std::vector<std::thread> threads;

            for(size_t di=0;di<miners.size();++di){
                threads.emplace_back([&,di]{
                    auto& m=*miners[di];
                    while(!g_stop.load()&&!found.load()&&Clock::now()<deadline){
                        uint64_t begin=cursor.fetch_add(m.batch());
                        if(begin>std::numeric_limits<uint32_t>::max())break;
                        uint64_t remain=(uint64_t(std::numeric_limits<uint32_t>::max())+1ULL)-begin;
                        uint32_t count=uint32_t(std::min<uint64_t>(m.batch(),remain));
                        auto r=m.mine(uint32_t(begin),count);
                        deviceHashes[di]+=r.tried;
                        if(r.found){
                            auto cpu=truHash(work.header,r.nonce);
                            if(cpu!=r.hash||!hashMeetsTargetLE(cpu,work.target)){
                                std::lock_guard<std::mutex>lk(g_printMutex);
                                if(!dashboard)std::cerr<<"[SAFETY] GPU "<<m.ref().index<<" returned invalid solution; ignored\n";
                                continue;
                            }
                            bool expected=false;
                            if(found.compare_exchange_strong(expected,true)){
                                winningNonce.store(r.nonce);
                                std::lock_guard<std::mutex>lk(winMx);
                                winningHash=cpu;
                            }
                        }
                    }
                });
            }
            for(auto&t:threads)t.join();

            uint64_t cycle=0;for(auto h:deviceHashes)cycle+=h;
            totalHashes+=cycle;st.totalHashes=totalHashes;
            double elapsed=std::chrono::duration<double>(Clock::now()-start).count();
            st.avgRate=elapsed>0?double(totalHashes)/elapsed:0;

            if(found.load()){
                uint32_t n=winningNonce.load();
                std::string hx;
                {std::lock_guard<std::mutex>lk(winMx);hx=bytesToHex(winningHash.data(),winningHash.size());}
                pushEvent(st.events,"FOUND block candidate h="+std::to_string(work.height)+" nonce="+std::to_string(n));
                try{
                    json sr=rpc.call("submitblock",json{{"browserCandidate",work.candidate},{"nonce",n}});
                    std::string status=sr.value("status",std::string("unknown"));
                    st.lastSubmit=status;
                    if(status=="accepted"){
                        ++st.sessionAccepted;
                        ++st.coreBlocks; // optimistic; getminerstatus later re-synchronizes this.
                        st.sessionRewardAtoms+=work.rewardAtoms;
                        st.tipHeight=std::max<uint64_t>(st.tipHeight,work.height);
                        recomputeHistoryMaturity(st,st.tipHeight);
                        const std::string acceptedHash=sr.value("hash",hx);
                        FoundBlock rec;
                        rec.height=work.height;
                        rec.hash=acceptedHash;
                        rec.rewardAtoms=work.rewardAtoms;
                        rec.time=clockStamp();
                        st.foundBlocks.push_front(std::move(rec));
                        while(st.foundBlocks.size()>8)st.foundBlocks.pop_back();

                        if(st.historyKnown){
                            bool already=false;
                            for(const auto& hb:st.miningHistory){
                                if(hb.height==work.height && (!acceptedHash.empty() && hb.blockHash==acceptedHash)){already=true;break;}
                            }
                            if(!already){
                                HistoryBlock hb;
                                hb.height=work.height;
                                hb.blockHash=acceptedHash;
                                hb.rewardAtoms=work.rewardAtoms;
                                hb.timestamp=static_cast<uint64_t>(std::time(nullptr));
                                hb.confirmations=1;
                                hb.mature=false;
                                st.miningHistory.insert(st.miningHistory.begin(),std::move(hb));
                                ++st.lifetimeBlocks;
                                st.lifetimeMinedAtoms+=work.rewardAtoms;
                                st.lifetimeImmatureAtoms+=work.rewardAtoms;
                            }
                        }
                        pushEvent(st.events,"BLOCK ACCEPTED h="+std::to_string(work.height)+"  +"+formatTruAtoms(work.rewardAtoms)+" TRU");
                    }else{
                        ++st.sessionRejected;
                        pushEvent(st.events,"Block submit: "+status+"  "+shortText(sr.dump(),45));
                    }
                }catch(const std::exception& e){
                    ++st.sessionRejected;
                    st.lastSubmit="rpc-error";
                    pushEvent(st.events,std::string("Submit RPC error: ")+shortText(e.what(),52));
                }
                extra=0;
            }

            auto now=Clock::now();
            double re=std::chrono::duration<double>(now-lastReport).count();
            if(!opt.noTelemetry&&re>=10.0){
                uint64_t delta=totalHashes-reportBase;
                try{
                    if(!st.registered){
                        try{
                            auto reg=rpc.call("registerminer",json{{"minerAddress",opt.minerAddr}});
                            st.registrationKnown=true;
                            st.registered=reg.value("success",true);
                            if(st.registered)pushEvent(st.events,"Core miner registration restored");
                        }catch(...){ }
                    }
                    auto tr=rpc.call("reportmineractivity",json{{"minerAddress",opt.minerAddr},{"hashesTried",delta},{"timeTaken",re}});
                    (void)tr;
                    st.telemetryOk=true;
                    ++st.telemetryReports;
                    reportBase=totalHashes;
                    lastReport=now;
                    try{
                        auto ms=rpc.call("getminerstatus",json{{"minerAddress",opt.minerAddr}});
                        st.registrationKnown=true;
                        st.registered=ms.value("isRegistered",st.registered);
                        st.coreRate=ms.value("currentHashRate",st.coreRate);
                        st.coreBlocks=ms.value("blocksMined",st.coreBlocks);
                    }catch(...){
                        // reportmineractivity is authoritative; status display is optional.
                    }
                }catch(const std::exception&e){
                    st.telemetryOk=false;
                    reportBase=totalHashes;
                    lastReport=now;
                    pushEvent(st.events,std::string("Telemetry RPC error: ")+shortText(e.what(),52));
                    if(!dashboard)std::cerr<<"[telemetry] "<<e.what()<<"\n";
                }
            }

            if(balanceRpcAvailable &&
               std::chrono::duration<double>(now-lastBalance).count()>=double(opt.balanceSeconds)){
                try{
                    auto bal=rpc.call("getbalance",json{{"address",opt.minerAddr}});
                    st.payoutBalanceAtoms=bal.value("atoms",st.payoutBalanceAtoms);
                    st.balanceKnown=true;
                    lastBalance=now;
                }catch(const std::exception& e){
                    const std::string msg=e.what();
                    if(!retryableRpcError(msg)){
                        balanceRpcAvailable=false;
                        st.balanceKnown=false;
                        pushEvent(st.events,"getbalance disabled: "+shortText(msg,48));
                    }
                    lastBalance=now;
                }
            }

            pollHistory();
            if(dashboard)renderDashboard(opt,miners,st,start,lastReport);
            else{
                printPlainStatus(work,totalHashes,st.avgRate,miners);
                std::cout<<" blocks="<<st.coreBlocks
                         <<" sessionReward="<<formatTruAtoms(st.sessionRewardAtoms)<<" TRU"
                         <<" lifetimeMined="<<(st.historyKnown?formatTruAtoms(st.lifetimeMinedAtoms):std::string("--"))<<" TRU"
                         <<" spendable="<<(st.balanceKnown?formatTruAtoms(st.payoutBalanceAtoms):std::string("--"))<<" TRU"
                         <<" rpcRetries="<<st.rpcRetries<<"\n";
            }
        }

        if(!opt.noTelemetry&&st.registered){
            try{
                rpc.call("unregisterminer",json{{"minerAddress",opt.minerAddr}});
                if(!dashboard)std::cout<<"[telemetry] miner unregistered cleanly\n";
            }catch(const std::exception& e){
                if(!dashboard)std::cerr<<"[telemetry] unregister failed: "<<e.what()<<"\n";
            }
        }
        if(!dashboard)std::cout<<"Stopping. hashes="<<totalHashes<<" sessionReward="<<formatTruAtoms(st.sessionRewardAtoms)<<" TRU\n";
        return 0;
    }catch(const std::exception&e){
        std::cerr<<"ERROR: "<<e.what()<<"\n";
        return 1;
    }
}
