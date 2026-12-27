#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace Guitar
{
// Индексы соответствуют табулатуре. Верхняя строка — тонкая первая струна.
constexpr int strings=6, frets=24, rate=48000;
constexpr int open[strings]={64,59,55,50,45,40};
constexpr double tolerance=35.;
double hz(double midi);
double cents(double frequency,int target);
int nearestOpen(double frequency);
struct Position
{
    int row=5,fret=0;
    int midi() const{return open[row]+fret;}
};
Position suggest(int midi);
struct Reading
{
    double frequency=0,clarity=0,rms=0;
    int midi=-1;
    double deviation=0;
    bool valid()const{return midi>=0;}
};
Reading measure(const int16_t* data,int frames,int sampleRate,int stride=1);
struct Pick
{
    double when=0;
    Reading tone;
};

// Времена атак привязаны к входным отсчётам, включая задержку накопления окна.
class Tracker
{
public:
    void reset(int sampleRate);
    void process(const int16_t* data,int frames,int channels,int channel,std::vector<Pick>& events);
    const Reading& pitch()const{return current;}
    double time()const{return double(consumed)/sampleRate;}
    double level()const{return rms;}
    bool clipped()const{return consumed<clipUntil;}
private:
    void block(std::vector<Pick>& events);
    std::array<int16_t,4096> history{};
    Reading current;
    int sampleRate=rate,hop=240,window=2400,used=0,stable=0,previous=-1,held=-1,quiet=0;
    int64_t consumed=0,clipUntil=0;
    double envelope=0,rms=0,attack=-1,lastEvent=-10;
    bool pending=false;
};

// Эталон, показ и упражнения используют локальный синтез.
int16_t pluck(double frequency,double elapsed,double strength=1.);
void addPluck(std::vector<int16_t>& pcm,double start,double frequency,double length,double strength=1.);
}
