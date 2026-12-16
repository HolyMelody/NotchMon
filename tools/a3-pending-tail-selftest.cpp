// Run only inside an isolated snapshot of the current main-tree sources.
#include <windows.h>
#include <stdio.h>
#include <string>
#include "test-root.h"
#include "../src/nm_exp.cpp"
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n",__LINE__,#x); return 1; } } while(0)
static bool Put(const wchar_t* p,const std::string& s) {
    FILE* f=_wfopen(p,L"wb"); if(!f)return false;
    bool ok=fwrite(s.data(),1,s.size(),f)==s.size(); return fclose(f)==0 && ok;
}
static std::string Row(long long t,int v) {
    char b[160]; snprintf(b,sizeof(b),"%lld,%d,500,100,90,3000,20,1,office\r\n",t,v); return b;
}
static bool Curve(int cap,int first,int last,int count) {
    std::vector<int> v((size_t)cap); std::vector<long long> t((size_t)cap); int ap=-1;
    int n=ExpCurve(v.data(),t.data(),cap,&ap);
    if(n!=count || !n || v[0]!=first || v[n-1]!=last) {
        printf("curve cap=%d n=%d first=%d last=%d\n",cap,n,n?v[0]:-1,n?v[n-1]:-1); return false;
    }
    for(int i=1;i<n;++i) if(v[i]!=v[i-1]+1 || t[i]<t[i-1]) return false;
    return true;
}
int main() {
    wchar_t root[MAX_PATH],csv[MAX_PATH],p[MAX_PATH];
    CHECK(NmTestRoot(L"a3_tail",root,MAX_PATH)); CHECK(ExpInit(root));
    _snwprintf_s(p,MAX_PATH,_TRUNCATE,L"%s\\data\\params_tail.json",root);
    CHECK(Put(p,"{\"param_version\":\"tail\",\"avail_low_mb\":800,\"standby_purge_mb\":1000,\"cooldown_normal_s\":120}"));
    CHECK(ExpInit(root)); long long now=Now();
    _snwprintf_s(p,MAX_PATH,_TRUNCATE,L"%s\\data\\runs.csv",root);
    CHECK(Put(p,std::string("run,applied_at,ver,prev\r\n1,")+std::to_string(now-3)+",tail,-\r\n"));
    _snwprintf_s(csv,MAX_PATH,_TRUNCATE,L"%s\\data\\samples.csv",root);
    CHECK(Put(csv,std::string(SAMP_HEADER)+"\r\n"));
    HANDLE lock=CreateFileW(csv,GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL);
    CHECK(lock!=INVALID_HANDLE_VALUE);
    for(int i=0;i<12;++i) ExpSample(1300+i,500,100,90,3000,20,1,"office");
    CHECK(s_sampN==12 && !s_sampWriteBlocked); CHECK(CloseHandle(lock));
    CHECK(Curve(32,1300,1311,12)); CHECK(Curve(6,1306,1311,6)); CHECK(Curve(1,1311,1311,1));
    NmProfile profiles[EXP_PROF_MAX];
    CHECK(ExpList(profiles,EXP_PROF_MAX)==1 && profiles[0].samples==12);
    s_sampPend+=Row(now,1312); ++s_sampN; ++s_sampGeneration;
    CHECK(ExpList(profiles,EXP_PROF_MAX)==1 && profiles[0].samples==13);
    CHECK(Curve(6,1307,1312,6));
    puts("PASS write outage: pending>6, cap 1/6/32, same-second order and list cache");
    CHECK(Put(csv,std::string(SAMP_HEADER)+"\r\n"+Row(now-2,-2)+Row(now-1,-1)));
    s_sampPend.clear();
    for(int i=0;i<20007;++i) s_sampPend+=Row(now,i);
    s_sampN=20007; ++s_sampGeneration;
    CHECK(Curve(7,20000,20006,7)); CHECK(Curve(20010,-2,20006,20009));
    CHECK(ExpList(profiles,EXP_PROF_MAX)==1 && profiles[0].samples==20000);
    Samp tail[9]; CHECK(LoadPendingSamples(tail,9)==9);
    for(int i=0;i<9;++i) CHECK(tail[i].avail==19998+i);
    s_sampPend+="bad\r\n0,1,2,3,4,5,6,7,-\r\n";
    CHECK(LoadPendingSamples(tail,9)==9 && tail[8].avail==20006);
    CHECK(LoadPendingSamples(NULL,9)==0 && LoadPendingSamples(tail,0)==0);
    puts("PASS 20007 pending: tail, disk merge, 20000-row list window, invalid rows");
    wprintf(L"Fixture preserved: %ls\n",root); return 0;
}
