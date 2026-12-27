#include "Guitar.h"
#include <algorithm>
#include <cmath>

namespace Guitar
{
double hz(double midi){return 440.*std::exp2((midi-69.)/12.);}
double cents(double frequency,int target){return 1200.*std::log2(frequency/hz(target));}
int nearestOpen(double frequency)
{
    if(frequency<=0)return -1;
    int row=0;
    for(int i=1;i<strings;i++)
        if(std::abs(cents(frequency,open[i]))<std::abs(cents(frequency,open[row])))row=i;
    return row;
}
Position suggest(int midi)
{
    const int value=std::clamp(midi,open[5],open[0]+frets);
    for(int row=0;row<strings;++row)
        if(value>=open[row])return {row,value-open[row]};
    return {};
}

Reading measure(const int16_t* data,int frames,int sampleRate,int stride)
{
    Reading result;
    if(!data || sampleRate<8000 || sampleRate>192000 || frames<sampleRate/30 || stride<=0)return result;
    // Нормированная автокорреляция с переменной длиной перекрытия (NSDF).
    // Суммируем отсчёты перед прореживанием и убираем постоянную составляющую.
    const int group=std::max(1,sampleRate/16000);
    const double sr=double(sampleRate)/group;
    const int count=std::min(frames/group,2048);
    std::array<double,2048> x;
    double mean=0;
    for(int i=0;i<count;++i)
    {
        double value=0;
        for(int k=0;k<group;++k)value+=data[(i*group+k)*stride];
        x[i]=value/(32768.*group);
        mean+=x[i];
    }
    mean/=count;
    double energy=0;
    for(int i=0;i<count;++i){x[i]-=mean;energy+=x[i]*x[i];}
    result.rms=std::sqrt(energy/count);
    if(result.rms<.002)return result;
    const int low=std::max(2,int(sr/1450.)),high=std::min(count/2,int(std::ceil(sr/68.)));
    if(low>=high || high+2>512)return result;
    std::array<double,512> corr{};
    double norm=2*energy;
    for(int lag=1;lag<=high+1;++lag)
    {
        norm-=x[lag-1]*x[lag-1]+x[count-lag]*x[count-lag];
        if(lag<low-1)continue;
        double dot=0;
        for(int i=0;i<count-lag;++i)dot+=x[i]*x[i+lag];
        corr[lag]=2*dot/std::max(norm,1e-12);
    }
    double strongest=0;
    for(int lag=low;lag<=high;++lag)
        if(corr[lag]>corr[lag-1] && corr[lag]>=corr[lag+1])
            strongest=std::max(strongest,corr[lag]);
    const double threshold=std::max(.79,.925*strongest);
    for(int lag=low;lag<=high;++lag)
    {
        const double left=corr[lag-1],peak=corr[lag],right=corr[lag+1];
        if(peak<threshold || peak<=left || peak<right)continue;
        const double delta=.5*(left-right)/(left-2*peak+right);
        const double f=sr/(lag+delta);
        if(f<69 || f>1440)continue;
        result.frequency=f;
        result.clarity=std::min(1.,peak);
        result.midi=int(std::lround(69+12*std::log2(f/440.)));
        result.deviation=cents(f,result.midi);
        return result;
    }
    return result;
}
void Tracker::reset(int newRate)
{
    *this=Tracker();
    sampleRate=std::clamp(newRate,8000,48000);
    hop=sampleRate/200;window=hop*10;
}
void Tracker::process(const int16_t* data,int frames,int channels,int channel,std::vector<Pick>& events)
{
    if(!data || frames<=0 || channel<0 || channel>=channels)return;
    for(int i=0;i<frames;++i)
    {
        const int16_t s=data[i*channels+channel];
        if(std::abs(int(s))>=32500)clipUntil=consumed+sampleRate/3;
        history[used++]=s;
        ++consumed;
        if(consumed%hop==0)block(events);
    }
}
void Tracker::block(std::vector<Pick>& events)
{
    double power=0;
    for(int i=used-hop;i<used;++i)
    {
        const double v=history[i]/32768.;
        power+=v*v;
    }
    const double levelNow=std::sqrt(power/hop),now=time();
    rms=std::max(levelNow,rms*.91);
    if(levelNow<.0025)++quiet;
    else
    {
        if(levelNow>.004 && now-lastEvent>.080 && !pending &&
            (quiet>=4 || levelNow>std::max(.004,envelope*2.15)))
        {
            attack=now-double(hop)/sampleRate;pending=true;
            previous=-1;stable=0;
        }
        quiet=0;
    }
    envelope=std::max(levelNow,envelope*.94);
    if(quiet>=5){current={};pending=false;held=-1;previous=-1;stable=0;}
    if(used<window)return;
    if(quiet<5 && (consumed/hop)%2==0)
    {
        const auto tone=measure(history.data(),window,sampleRate);
        if(tone.valid())
        {
            stable=tone.midi==previous?stable+1:1;
            previous=tone.midi;
            if(stable>=2)current=tone;
            if(stable>=2 && ((pending && now-attack>=.058) ||
                (!pending && tone.midi!=held && stable>=3 && now-lastEvent>.10 && levelNow>.004)))
            {
                const double when=pending?attack:now-.05;
                if(when-lastEvent>=.068)
                {
                    events.push_back({when,tone});
                    lastEvent=when;held=tone.midi;
                }
                pending=false;
            }
        }
        else {current={};stable=0;previous=-1;}
        if(pending && now-attack>.135)pending=false;
    }
    std::move(history.begin()+hop,history.begin()+window,history.begin());
    used-=hop;
}
int16_t pluck(double frequency,double elapsed,double strength)
{
    if(elapsed<0 || frequency<=0)return 0;
    const double a=6.283185307179586*frequency*elapsed;
    const double attack=std::min(1.,elapsed*650.);
    double v=.69*std::sin(a)+.235*std::sin(2*a+.21)+.135*std::sin(3*a-.43)+.07*std::sin(4*a);
    return int16_t(std::clamp(strength*attack*std::exp(-3.1*elapsed)*v,-1.,1.)*28000);
}
void addPluck(std::vector<int16_t>& pcm,double start,double frequency,double length,double strength)
{
    const int begin=int(std::round(start*rate)),n=int(length*rate);
    for(int i=0;i<n && begin+i<int(pcm.size());++i)
    {
        if(begin+i<0)continue;
        const int value=pluck(frequency,double(i)/rate,strength*std::min(1.,(n-i)/300.));
        pcm[begin+i]=int16_t(std::clamp(int(pcm[begin+i])+value,-32768,32767));
    }
}
}
