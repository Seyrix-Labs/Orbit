#include "filesystem/directory_model.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <algorithm>
#include <malloc.h>
#include <fstream>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string_view>

namespace {
struct Memory { qint64 rss=0, pss=0, anonymous=0, file=0; int threads=0; };

Memory sample() {
    Memory result;
    std::ifstream maps("/proc/self/smaps_rollup");
    std::string line;
    while (std::getline(maps,line)) {
        std::istringstream row(line);
        std::string key; qint64 value=0;
        if (!(row>>key>>value)) continue;
        if (key=="Rss:") result.rss=value;
        else if (key=="Pss:") result.pss=value;
        else if (key=="Pss_Anon:") result.anonymous=value;
        else if (key=="Pss_File:") result.file=value;
    }
    std::ifstream status("/proc/self/status");
    while (std::getline(status,line)) if(line.starts_with("Threads:")) result.threads=std::stoi(line.substr(8));
    return result;
}

void trackPeak(Memory &peak) {
    const Memory now=sample();
    peak.rss=std::max(peak.rss,now.rss); peak.pss=std::max(peak.pss,now.pss);
    peak.anonymous=std::max(peak.anonymous,now.anonymous); peak.file=std::max(peak.file,now.file);
    peak.threads=std::max(peak.threads,now.threads);
}

bool waitFor(DirectoryModel &model, int rows, Memory &peak, qint64 *elapsedMs=nullptr, int timeoutMs=120000) {
    QElapsedTimer timer; timer.start();
    qint64 nextSample=0;
    while (timer.elapsed()<timeoutMs) {
        QCoreApplication::processEvents();
        if(model.state()==QStringLiteral("ready")&&model.rowCount()==rows) {
            if (elapsedMs) *elapsedMs=timer.elapsed();
            return true;
        }
        if(timer.elapsed()>=nextSample){trackPeak(peak);nextSample=timer.elapsed()+20;}
        QThread::msleep(2);
    }
    return false;
}

void report(const char *phase, int cycle, DirectoryModel &model, Memory &peak, qint64 elapsedMs=0) {
    const Memory now=sample();
    trackPeak(peak);
    const auto allocator=mallinfo2();
    std::cout<<phase<<','<<cycle<<','<<model.rowCount()<<','<<elapsedMs<<','<<now.rss<<','<<now.pss<<','<<now.anonymous<<','<<now.file<<','<<now.threads
             <<','<<allocator.uordblks/1024<<','<<allocator.fordblks/1024<<','<<allocator.hblkhd/1024<<','<<allocator.arena/1024<<','<<allocator.keepcost/1024<<','<<model.historySize()<<','<<model.historyIndex()<<','<<DirectoryModel::liveGenerationCount()<<','<<DirectoryModel::liveGenerationMappedBytes()<<std::endl;
}

void settle(int seconds, const char *phase, int cycle, DirectoryModel &model, Memory &peak) {
    QElapsedTimer timer; timer.start(); qint64 nextSample=0;
    while(timer.elapsed()<seconds*1000LL){
        QCoreApplication::processEvents();
        if(timer.elapsed()>=nextSample){trackPeak(peak);nextSample=timer.elapsed()+20;}
        QThread::msleep(2);
    }
    report(phase,cycle,model,peak);
}
}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    if(argc<4||argc>6) { std::cerr<<"usage: orbit_memory_benchmark POPULATED EMPTY EXPECTED_ROWS [CYCLES] [--trim]\n"; return 2; }
    const QString populated=QString::fromLocal8Bit(argv[1]);
    const QString empty=QString::fromLocal8Bit(argv[2]);
    const int expected=std::stoi(argv[3]);
    const int cycles=argc>=5&&std::string_view(argv[4])!="--trim"?std::stoi(argv[4]):(expected==100000?20:0);
    const bool trim=(argc==5&&std::string_view(argv[4])=="--trim")||(argc==6&&std::string_view(argv[5])=="--trim");
    DirectoryModel model;
    Memory peak{};
    std::cout<<"phase,cycle,live_rows,operation_ms,rss_kib,pss_kib,anonymous_kib,file_kib,threads,glibc_uordblks_kib,glibc_fordblks_kib,glibc_hblkhd_kib,glibc_arena_kib,glibc_keepcost_kib,history_size,history_cursor,live_generations,live_generation_mapped_bytes\n";
    qint64 elapsedMs=0;
    model.setPath(empty);
    if(!waitFor(model,0,peak,&elapsedMs)) { std::cerr<<"initial empty navigation timed out\n"; return 1; }
    report("baseline_empty",0,model,peak,elapsedMs);
    model.setPath(populated);
    if(!waitFor(model,expected,peak,&elapsedMs)) { std::cerr<<"populated navigation timed out or row count differs from EXPECTED_ROWS\n"; return 1; }
    report("populated",0,model,peak,elapsedMs);
    if(expected==100000) for(const int seconds : {1,5,30}) {
        settle(seconds-(seconds==1?0:seconds==5?1:5),"populated_settle",seconds,model,peak);
    }
    for(int cycle=1;cycle<=cycles;++cycle) {
        model.setPath(empty);
        if(!waitFor(model,0,peak,&elapsedMs)) { std::cerr<<"empty navigation timed out\n"; return 1; }
        report("empty",cycle,model,peak,elapsedMs);
        if(cycle==1&&expected==100000) {
            settle(1,"empty_settle",1,model,peak);
            settle(4,"empty_settle",5,model,peak);
            settle(25,"empty_settle",30,model,peak);
        }
        model.setPath(populated);
        if(!waitFor(model,expected,peak,&elapsedMs)) { std::cerr<<"populated navigation timed out\n"; return 1; }
        report("populated_cycle",cycle,model,peak,elapsedMs);
    }
    if(cycles>0) {
        model.setPath(empty);
        if(!waitFor(model,0,peak,&elapsedMs)) { std::cerr<<"final empty navigation timed out\n"; return 1; }
        settle(30,"final_empty",cycles,model,peak);
        if(trim) { report("before_trim",cycles,model,peak); malloc_trim(0); report("after_trim",cycles,model,peak); }
    }
    std::cout<<"peak,-1,0,0,"<<peak.rss<<','<<peak.pss<<','<<peak.anonymous<<','<<peak.file<<','<<peak.threads<<std::endl;
    if (const char *path=std::getenv("ORBIT_BENCHMARK_MALLOC_INFO")) {
        if (FILE *file=std::fopen(path,"w")) { malloc_info(0,file); std::fclose(file); }
    }
}
