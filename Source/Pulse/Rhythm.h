#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include "Guitar.h"
#include "Chords.h"

// Время в секундах отсчитывается от первого отсчёта фонограммы.
namespace PulseRhythm
{
struct Note
{
    double time = 0;
    int lane = 0;
    bool accent = false;
    int midi = -1;
    double duration = 0;
    int fret = 0;
    bool suggested = false;
    void place(int row,int number)
    {
        lane=row;fret=number;midi=Guitar::open[row]+number;suggested=false;
    }
};
inline bool earlier(const Note& a, const Note& b)
{
    return a.time == b.time ? a.lane < b.lane : a.time < b.time;
}
struct Chart
{
    double bpm = 120, first = 0, confidence = 0;
    std::vector<Note> notes;
    double snap(double time, int division) const
    {
        if (division == 0) return time;
        const double step = 240.0 / (bpm * division);
        return first + std::round((time-first)/step)*step;
    }
};
struct Attack { double t, power, brightness; };
struct Peaks
{
    std::vector<float> envelope;
    std::vector<Attack> attacks;
};
inline Peaks extract(const int16_t* pcm, int frames, int rate, int channels)
{
    Peaks peaks;
    if (rate<8000 || frames<rate/4 || (channels!=1 && channels!=2)) return peaks;
    // 5 мс. Раздельно отслеживаем рост энергии низких частот, середины и высоких.
    const int blocks=int(double(frames)*200/rate);
    std::vector<double> flux(blocks);
    std::vector<double> brightness(blocks);
    std::array<double,3> history{};
    double low[2]={},mid[2]={};
    const double lo=1-std::exp(-6.283185*160/rate), hi=1-std::exp(-6.283185*1800/rate);
    for(int i=0;i<blocks;i++)
    {
        int begin=int(int64_t(i)*rate/200),end=int(int64_t(i+1)*rate/200);
        std::array<double,3> energy{};
        double peak=0;
        for(int j=begin;j<end;j++)
        for(int ch=0;ch<channels;ch++)
        {
            double x=pcm[j*channels+ch]/32768.0;
            low[ch]+=lo*(x-low[ch]);
            mid[ch]+=hi*(x-mid[ch]);
            double b=mid[ch]-low[ch],c=x-mid[ch];
            energy[0]+=low[ch]*low[ch];
            energy[1]+=b*b;
            energy[2]+=c*c;
            peak=std::max(peak,std::abs(x));
        }
        peaks.envelope.push_back(float(peak));
        brightness[i]=(energy[1]+2*energy[2])/(1e-10+energy[0]+energy[1]+energy[2]);
        for(int band=0;band<3;band++)
        {
            double val=std::sqrt(energy[band]/((end-begin)*channels));
            flux[i]+=std::max(0.,val-history[band]);
            history[band]=std::max(val,history[band]*.90);
        }
    }
    std::vector<double> novelty(blocks);
    for(int i=0;i<blocks;i++)
        for(int k=0;k<4 && i+k<blocks;k++) novelty[i]+=flux[i+k]*(1.0-.18*k);
    auto sorted=novelty;
    std::sort(sorted.begin(),sorted.end());
    const double floor=std::max(.00025,sorted[blocks*97/100]*.08);
    for(int i=0;i<blocks;i++)
    {
        double base=0; bool peak=true;
        const int from=std::max(0,i-35),to=std::min(blocks,i+36);
        for(int j=from;j<to;j++)
        {
            base+=novelty[j];
            if(std::abs(i-j)<10 && novelty[j]>novelty[i]) peak=false;
        }
        if(!peak || novelty[i]<floor+base*2.35/(to-from))continue;
        int start=i;
        while(start>0 && start>i-4 && flux[start-1]>.08*novelty[i])--start;
        Attack a{start*.005,novelty[i],brightness[i]};
        if(!peaks.attacks.empty() && a.t-peaks.attacks.back().t<.085)
        {
            if(a.power>peaks.attacks.back().power)peaks.attacks.back()=a;
        }
        else peaks.attacks.push_back(a);
    }
    return peaks;
}
// Гистограмма интервалов поддерживает пропуск долей. Фаза определяется
// отдельно, поэтому вступительная тишина сохраняется и при сдвиге темпа.
inline Chart draft(const std::vector<Attack>& attacks)
{
    Chart chart;
    if(attacks.empty()) return chart;
    std::vector<double> power;
    for(const auto& hit:attacks)power.push_back(hit.power);
    std::sort(power.begin(),power.end());
    const double med=power[power.size()/2], strong=power[power.size()*9/10];
    auto weight=[&](double v){return std::min(1.6,std::sqrt(v/(med+1e-8)));};
    std::array<double,1202> hist{};
    for(size_t i=0;i<attacks.size();i++)
    for(size_t j=i+1;j<attacks.size();j++)
    {
        double dt=attacks[j].t-attacks[i].t;
        if(dt>=5.96)break;
        hist[size_t(std::lround(dt*200))]+=weight(attacks[i].power)*weight(attacks[j].power);
    }
    double best=0;
    for(int tenth=600;tenth<=2000;tenth++)
    {
        const double lag=120000.0/tenth;
        double score=0;
        for(int n=1;n<=6;n++)
        {
            const double center=n*lag;
            if(center>1180)break;
            const double sigma=2.4+.55*n;
            double sum=0;
            for(int j=int(center)-16;j<=int(center)+16;j++)
            {
                double d=(j-center)/sigma;
                sum+=hist[j]*std::exp(-.5*d*d);
            }
            score+=sum/std::sqrt(double(n));
        }
        double bias=(tenth<765?.94:tenth>1800?.97:1.);
        score*=bias*(1.-.016*std::abs(std::log(tenth/1200.)));
        if(score>best){best=score;chart.bpm=tenth*.1;}
    }
    double step=60./chart.bpm,phase=0,quality=-1,totalWeight=0;
    for(const auto& hit:attacks)totalWeight+=weight(hit.power);
    for(int i=0;i<128;i++)
    {
        double test=i*step/128.,score=0;
        for(const auto& hit:attacks)
        {
            double d=std::remainder(hit.t-test,step);
            score+=weight(hit.power)*std::max(0.,1-std::abs(d)/.065);
        }
        if(score>quality){quality=score;phase=test;}
    }
    // Линейная подгонка убирает накопление ошибки округления BPM в длинной записи.
    for(int pass=0;pass<2;pass++)
    {
        double w=0,x=0,y=0,xx=0,xy=0;
        for(const auto& hit:attacks)
        {
            const double n=std::round((hit.t-phase)/step), p=weight(hit.power);
            if(std::abs(hit.t-phase-n*step)>.055)continue;
            w+=p;x+=n*p;y+=hit.t*p;xx+=n*n*p;xy+=n*hit.t*p;
        }
        if(w*xx-x*x>1){
            step=std::clamp((w*xy-x*y)/(w*xx-x*x),.3,1.);
            phase=(y-step*x)/w;
        }
    }
    chart.bpm=std::round(60000./step)/1000.;
    chart.first=attacks.front().t;
    for(const auto& hit:attacks)
    {
        double aligned=phase+step*std::round((hit.t-phase)/step);
        if(std::abs(aligned-hit.t)<.06 && hit.power>=med*.28){chart.first=std::max(0.,aligned);break;}
    }
    chart.confidence=attacks.size()<4?0:std::clamp(quality/totalWeight,0.,1.);
    const double accentGate=std::max(med*1.14,strong*.82);

    for(const auto& hit:attacks)
    {
        if(hit.power<med*.24)continue;
        double index=(hit.t-chart.first)/step,near=std::round(index*2.)*.5;
        double t=std::abs(index-near)*step<.038?chart.first+near*step:hit.t;
        if(t<0)t=hit.t;
        if(!chart.notes.empty() && t-chart.notes.back().time<std::min(.155,step*.42))continue;
        const bool accent=hit.power>=accentGate;
        const int row=5-std::clamp(int(hit.brightness*3.),0,5);
        chart.notes.push_back({t,row,accent,Guitar::open[row],0,0,true});
    }
    return chart;
}
// Аккорд состоит из событий одной позиции шкалы, включая погрешность записи JSON.
inline size_t endGroup(const Chart& chart,size_t first)
{
    size_t i=first;
    while(i<chart.notes.size() && chart.notes[i].time-chart.notes[first].time<.001)++i;
    return i;
}
inline size_t startGroup(const Chart& chart,size_t index)
{
    if(index>=chart.notes.size())return chart.notes.size();
    size_t i=index;
    while(i && chart.notes[index].time-chart.notes[i-1].time<.001)--i;
    return i;
}
inline Guitar::Chord group(const Chart& c,size_t index)
{
    Guitar::Chord result;
    const size_t last=endGroup(c,index);
    for(size_t i=index;i<last;i++)
        result.add({0,1,1,c.notes[i].midi,0});
    return result;
}
struct Match
{
    size_t first=0;
    int total=0,right=0,other=0,rows=0,missing=0,bad=-1,grade=0;
    bool complete()const{return total>0 && right==total && !other;}
};
struct Run
{
    std::vector<int> grade;
    int combo=0,best=0,hits=0,misses=0,perfect=0,score=0,extra=0;
    size_t cursor=0;
    void reset(size_t n){*this=Run();grade.assign(n,0);}
    void advance(const Chart& c,double t)
    {
        while(cursor<c.notes.size() && c.notes[cursor].time<t-.145)
        {
            if(!grade[cursor]){grade[cursor]=-1;misses++;combo=0;}
            cursor++;
        }
    }
    int strike(const Chart& c,double t,int midi,double deviation=0)
    {
        advance(c,t);
        double diff=.145;
        size_t index=c.notes.size();
        for(size_t i=cursor;i<c.notes.size() && c.notes[i].time<=t+.145;i++)
        {
            const auto& n=c.notes[i];double d=std::abs(n.time-t);
            if(n.midi==midi && std::abs(deviation)<=Guitar::tolerance && !grade[i] && d<=diff){index=i;diff=d;}
        }
        if(index==c.notes.size()){combo=0;extra++;return 0;}
        hits++;best=std::max(best,++combo);
        int value=diff<=.055?2:1;
        if(value==2)perfect++;
        score+=(value*50+std::min(50,combo))*(c.notes[index].accent?2:1);
        return grade[index]=value;
    }
    // Сравниваем единственный удар с ближайшим аккордом. Это исключает
    // перенос лишних звуков на соседние события и повторный зачёт унисона.
    Match strum(const Chart& c,double t,const Guitar::Chord& played)
    {
        advance(c,t);
        Match result;
        result.first=c.notes.size();
        double distance=.145;
        for(size_t i=cursor;i<c.notes.size() && c.notes[i].time<=t+.145;i=endGroup(c,i))
        {
            double d=std::abs(c.notes[i].time-t);
            if(d>distance)continue;
            const size_t last=endGroup(c,i);
            for(size_t k=i;k<last;++k)if(!grade[k]){result.first=i;distance=d;break;}
        }
        const size_t last=endGroup(c,result.first);
        result.total=int(last-result.first);
        result.grade=distance<=.055?2:1;
        bool matched[Guitar::strings]={};
        for(size_t i=result.first;i<last;++i)
        {
            if(grade[i])continue;
            const auto& wanted=c.notes[i];
            bool hit=false;
            for(int j=0;j<played.count;++j)
            {
                const auto& p=played.tones[j];
                if(matched[j] || wanted.midi!=p.midi || std::abs(p.deviation)>Guitar::tolerance)continue;
                hit=matched[j]=true;
                result.rows|=1<<wanted.lane;
                ++result.right;
                grade[i]=result.grade;
                ++hits;
                best=std::max(best,++combo);
                if(result.grade==2)++perfect;
                score+=(result.grade*50+std::min(50,combo))*(wanted.accent?2:1);
                break;
            }
            if(!hit)result.missing|=1<<wanted.lane;
        }
        for(int i=0;i<played.count;++i)if(!matched[i])
        {
            ++result.other;if(result.bad<0)result.bad=played.tones[i].midi;
        }
        if(result.other){extra+=result.other;combo=0;}
        if(!result.right)result.grade=0;
        return result;
    }
    double accuracy() const{return 50.*(hits+perfect)/std::max(1,hits+misses+extra);}
};
}
