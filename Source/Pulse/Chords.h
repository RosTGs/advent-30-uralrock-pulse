#pragma once
#include "Guitar.h"
#include <string>

namespace Guitar
{
struct Chord
{
    std::array<Reading,strings> tones{};
    int count=0;
    bool contains(int midi) const;
    void add(Reading tone);
    std::string name() const;
    bool same(const Chord& other) const;
    // Номер лада для каждой струны, индекс 0 соответствует первой струне.
    std::array<int,strings> fingering() const;
};
Chord listen(const int16_t* input,int frames,int sr,int stride=1);
struct Strum
{
    double when=0;
    Chord chord;
};
class Band
{
public:
    void reset(int sampleRate);
    void process(const int16_t* input,int frames,int channels,int channel,std::vector<Strum>& events);
    const Chord& chord() const{return sounding;}
    double time() const{return double(total)/sr;}
    double level() const{return peak;}
private:
    int sr=rate,hop=240,window=5760,used=0,quiet=0,steady=0;
    int64_t total=0;
    double peak=0,envelope=0,onset=-1,last=-1,checkAt=0;
    std::array<int16_t,6400> memory{};
    Chord sounding,previous,recent;
    void block(std::vector<Strum>& events);
};
}
