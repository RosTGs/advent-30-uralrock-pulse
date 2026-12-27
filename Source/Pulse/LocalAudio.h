#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace LocalAudio
{
struct Clip
{
    std::vector<int16_t> pcm;
    int rate=0, channels=0;
    int frames()const{return channels>0?int(pcm.size())/channels:0;}
    double length()const{return rate>0?double(frames())/rate:0.;}
};
bool replaceChart(const wchar_t* temp, const wchar_t* finalPath);
std::wstring choose(void* parent);
bool decode(const wchar_t* path, Clip& result, std::wstring& error);
std::vector<std::wstring> sources();
class Input
{
    struct Handle;
    Handle* active=nullptr;
public:
    Input()=default;
    Input(const Input&)=delete;
    Input& operator=(const Input&)=delete;
    ~Input();
    bool start(int device);
    void stop();
    bool running()const{return active!=nullptr;}
    int rate()const;
    int channels()const;
    bool read(std::vector<int16_t>& data);
};
class Player
{
    struct Handle;
    Handle* active=nullptr;
public:
    Player()=default;
    Player(const Player&)=delete;
    Player& operator=(const Player&)=delete;
    ~Player();
    bool play(Clip& clip,double start);
    void stop();
    bool running() const{return active!=nullptr;}
    double seconds() const;
};
}
