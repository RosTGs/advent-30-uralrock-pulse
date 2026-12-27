#include "Chords.h"
#include <algorithm>
#include <cmath>
#include <complex>

namespace Guitar
{
bool Chord::contains(int key)const
{
    for(int i=0;i<count;++i)if(tones[i].midi==key)return true;
    return false;
}
void Chord::add(Reading t)
{
    if(count==strings || !t.valid() || contains(t.midi))return;
    int i=count++;
    while(i>0 && tones[i-1].midi>t.midi){tones[i]=tones[i-1];--i;}
    tones[i]=t;
}
bool Chord::same(const Chord& other)const
{
    if(count!=other.count)return false;
    for(int i=0;i<count;++i)if(tones[i].midi!=other.tones[i].midi)return false;
    return true;
}
std::string Chord::name() const
{
    static const char* labels[]={"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    if(!count)return {};
    int mask=0;
    for(int i=0;i<count;++i)mask|=1<<(tones[i].midi%12);
    const int bass=tones[0].midi%12;
    if(count==1)return std::string(labels[bass])+std::to_string(tones[0].midi/12-1);
    struct Shape {int bits;const char* suffix;};
    constexpr int m3=1<<3,M3=1<<4,P5=1<<7,m7=1<<10,M7=1<<11;
    constexpr Shape shapes[]={{1|M3|P5,""},{1|m3|P5,"m"},{1|P5,"5"},{1|M3|P5|m7,"7"},
        {1|m3|P5|m7,"m7"},{1|M3|P5|M7,"maj7"},{1|4|P5,"sus2"},{1|32|P5,"sus4"},
        {1|m3|64,"dim"},{1|M3|256,"aug"},{1|M3|P5|512,"6"},{1|m3|P5|512,"m6"},
        {1|4|M3|P5,"add9"},{1|m3|64|m7,"m7b5"},{1|m3|64|512,"dim7"}};
    for(int j=0;j<12;++j)
    {
        const int root=(bass+j)%12;
        const int relative=((mask>>root)|(mask<<(12-root)))&4095;
        for(auto shape:shapes)if(shape.bits==relative)
        {
            std::string out=std::string(labels[root])+shape.suffix;
            if(root!=bass)out+=std::string("/")+labels[bass];
            return out;
        }
    }
    return {};
}
std::array<int,strings> Chord::fingering() const
{
    std::array<int,strings> trial,best;
    trial.fill(-1);best=trial;
    int lowest=100000;
    auto visit=[&](auto&& self,int index,int row,int cost,int low,int high)->void
    {
        if(cost>=lowest)return;
        if(index==count){best=trial;lowest=cost;return;}
        for(int r=row;r>=count-index-1;--r)
        {
            const int f=tones[index].midi-open[r];
            if(f<0 || f>frets)continue;
            const int a=f?std::min(low,f):low,b=std::max(high,f);
            const int span=std::max(0,b-a);
            trial[r]=f;
            self(self,index+1,r-1,cost+f*2+4*span+std::max(0,span-4)*12+(index?row-r:0),a,b);
            trial[r]=-1;
        }
    };
    visit(visit,0,strings-1,0,frets,0);
    return best;
}

namespace
{
constexpr int fftSize=4096;
using Complex=std::complex<double>;
using Buffer=std::array<Complex,fftSize>;
void fft(Buffer& x)
{
    for(int i=1,j=0;i<fftSize;++i)
    {
        int b=fftSize>>1;
        for(;j&b;b>>=1)j^=b;
        j^=b;
        if(i<j)std::swap(x[i],x[j]);
    }
    for(int len=2;len<=fftSize;len*=2)
    {
        const auto rotation=std::polar(1.,-6.283185307179586/len);
        for(int i=0;i<fftSize;i+=len)
        {
            Complex w=1.;
            for(int j=0;j<len/2;++j)
            {
                const auto a=x[i+j],b=w*x[i+j+len/2];
                x[i+j]=a+b;x[i+j+len/2]=a-b;w*=rotation;
            }
        }
    }
}
struct Peak {double f,amp;};
struct Candidate {Reading note;double strength;};
}

Chord listen(const int16_t* input,int frames,int sr,int stride)
{
    Chord out;
    if(!input || sr<8000 || sr>192000 || frames<sr/13 || stride<=0)return out;
    const int group=std::max(1,sr/10500);
    const int n=std::min(frames/group,fftSize);
    const double bin=double(sr)/(group*fftSize);
    Buffer x{};
    double power=0,mean=0;
    for(int i=0;i<n;++i)
    {
        double s=0;
        for(int k=0;k<group;++k)s+=input[(i*group+k)*stride];
        s/=32768.*group;
        mean+=s;power+=s*s;x[i]=s;
    }
    mean/=n;
    const double rms=std::sqrt(std::max(0.,power/n-mean*mean));
    if(rms<.002)return out;
    // Сглаживание краёв отделяет соседние пики. Нулевое дополнение
    // позволяет точнее интерполировать частоту между отсчётами спектра.
    for(int i=0;i<n;++i)x[i]=(x[i]-mean)*(.5-.5*std::cos(6.283185307179586*i/(n-1)));
    fft(x);
    std::array<double,fftSize/2> mag;
    double top=0;
    for(int k=0;k<fftSize/2;++k)
    {
        mag[k]=std::abs(x[k])*4/n;
        if(k*bin>65)top=std::max(top,mag[k]);
    }
    if(top<.29*rms)return out;
    std::vector<Peak> peaks;
    for(int k=2;k<fftSize/2-2;++k)
    {
        const double a=mag[k-1],b=mag[k],c=mag[k+1];
        if(b<.023*top || b<=a || b<c || k*bin<65)continue;
        const double l=std::log(std::max(a,1e-12)/b),r=std::log(std::max(c,1e-12)/b);
        const double delta=.5*(l-r)/(l+r);
        peaks.push_back({(k+delta)*bin,b*std::exp(.25*(l-r)*delta)});
    }
    if(peaks.empty() || peaks.size()>140)return out;
    auto amplitude=[&](double f)
    {
        double a=0;
        const double edge=std::max(3.,.010*f);
        for(auto p:peaks)if(std::abs(p.f-f)<edge)a=std::max(a,p.amp);
        return a;
    };
    std::vector<Candidate> candidates;
    for(auto p:peaks)
    {
        if(p.f<79 || p.f>1360 || p.amp<top*.125)continue;
        const int key=int(std::lround(69+12*std::log2(p.f/440.)));
        if(key<40 || key>88)continue;
        const double dev=cents(p.f,key);
        double harmonic=0,source=0,combined=0;
        for(const auto& low:candidates)
        {
            const double ratio=p.f/low.note.frequency;
            const int multiple=int(std::lround(ratio));
            if(multiple<2 || multiple>10 || std::abs(ratio-multiple)>.018*multiple)continue;
            const double scale=multiple==2?.54:multiple==3?.32:multiple==4?.18:.1;
            combined+=low.strength*scale;
            harmonic=std::max(harmonic,low.strength*scale);
            source=std::max(source,low.strength);
        }
        // У настоящей верхней ноты есть собственная серия частичных тонов.
        // Для совпадающих гармоник проверяем и амплитуду, и независимую поддержку.
        const double h2=amplitude(2*p.f),h3=amplitude(3*p.f),h5=amplitude(5*p.f);
        if(harmonic>0)
        {
            const bool solid=p.amp>std::max({harmonic,source*.57,combined*.89}) && p.amp>top*.26;
            // Третья гармоника может совпасть с гармоникой соседней квинты.
            // Для тихого удвоения баса в таком случае ищем ещё один признак.
            bool shared=false;
            for(const auto& low:candidates)
                if(std::abs(3*p.f-4*low.note.frequency)<.04*p.f)shared=true;
            const double gate=shared && h3>p.amp && h5<top*.06 ? .20 : .165;
            const bool supported=(h3>top*.118 || h5>top*.093) && h2>source*gate && p.amp>top*.15;
            if(!solid && !supported)continue;
        }
        const double score=p.amp+.36*h2+.45*h3;
        candidates.push_back({{p.f,score/top,rms,key,dev},p.amp});
    }
    std::sort(candidates.begin(),candidates.end(),[](auto a,auto b){return a.note.clarity>b.note.clarity;});
    for(const auto& c:candidates)
    {
        if(c.note.clarity<.20)continue;
        Chord next=out;next.add(c.note);
        const auto shape=next.fingering();
        if(std::count_if(shape.begin(),shape.end(),[](int f){return f>=0;})==next.count)out=next;
    }
    // Щипок у подставки может дать вторую гармонику громче основной.
    // Когда все пики лежат на одной серии частичных тонов и её
    // третья гармоника выражена, сверяем период с тюнером.
    if(out.count>=2)
    {
        const double f=out.tones[0].frequency;
        const double a=amplitude(f),b=amplitude(2*f),c=amplitude(3*f);
        bool series=b>1.35*a && c>.45*a && amplitude(4*f)<.32*b;
        for(int i=1;i<out.count;++i)
        {
            const double multiple=out.tones[i].frequency/f;
            if(std::abs(multiple-std::round(multiple))>.015*multiple)series=false;
        }
        if(series)
        {
            const auto one=measure(input,frames,sr,stride);
            if(one.midi==out.tones[0].midi && one.clarity>.91)
            {
                out={};out.add(one);
            }
        }
    }
    return out;
}

void Band::reset(int sampleRate)
{
    sr=std::clamp(sampleRate,8000,48000);
    hop=sr/200;window=hop*24;
    total=0;used=quiet=steady=0;onset=last=-1;peak=envelope=checkAt=0;
    sounding={};previous={};recent={};
}
void Band::process(const int16_t* input,int frames,int channels,int channel,std::vector<Strum>& events)
{
    if(!input || frames<=0 || channel<0 || channel>=channels)return;
    for(int i=0;i<frames;++i)
    {
        memory[used++]=input[i*channels+channel];
        ++total;
        if(total%hop==0)block(events);
    }
}
void Band::block(std::vector<Strum>& events)
{
    const double now=time();
    double power=0;
    for(int i=used-hop;i<used;++i)
    {
        const double v=memory[i]/32768.;power+=v*v;
    }
    const double amount=std::sqrt(power/hop);
    peak=std::max(peak*.91,amount);
    if(amount<.0025)++quiet;
    else
    {
        if(amount>.004 && now-last>.085 && onset<0 && (quiet>=4 || amount>std::max(.004,envelope*2.35)))
        {
            onset=now-double(hop)/sr;
            checkAt=onset+.12;steady=0;previous={};
        }
        quiet=0;
    }
    envelope=std::max(amount,envelope*.94);
    if(quiet>=5){sounding={};recent={};onset=-1;steady=0;previous={};}
    if(quiet<5 && used>=window && now+1e-6>=checkAt)
    {
        checkAt=now+.020;
        Chord heard=listen(memory.data(),window,sr);
        if(heard.count==1)
        {
            // Отдельная нота использует точную оценку тюнера.
            const auto one=measure(memory.data()+window-hop*10,hop*10,sr);
            if(one.valid() && one.midi==heard.tones[0].midi)heard.tones[0]=one;
        }
        steady=heard.same(previous)?steady+1:1;
        previous=heard;
        if(heard.count && (onset>=0 || steady>=2))sounding=heard;
        // Плавная смена аппликатуры тоже создаёт событие. Новая высота
        // вместе с исчезновением старой отличает смену от биений обертонов.
        int added=0,oldMask=0,newMask=0;
        for(int i=0;i<recent.count;++i)oldMask|=1<<(recent.tones[i].midi%12);
        for(int i=0;i<heard.count;++i)
        {
            if(!recent.contains(heard.tones[i].midi))++added;
            newMask|=1<<(heard.tones[i].midi%12);
        }
        const int dropped=recent.count+added-heard.count;
        const bool changeOfShape=oldMask!=newMask && dropped>0 &&
            (added>=2 || (added && heard.count==recent.count && !heard.name().empty()));
        const bool changed=(!recent.count && added) || (recent.count==1 && added && dropped) || changeOfShape;
        if(heard.count && (onset>=0 || (steady>=3 && changed && now-last>.16 && amount>.004)))
        {
            const double when=onset>=0?onset:now-.137;
            if(when-last>.073)
            {
                events.push_back({when,heard});
                last=when;recent=heard;
            }
            onset=-1;
        }
        if(onset>=0 && now-onset>.18)onset=-1;
    }
    if(used==window)
    {
        std::move(memory.begin()+hop,memory.begin()+window,memory.begin());
        used-=hop;
    }
}
}
