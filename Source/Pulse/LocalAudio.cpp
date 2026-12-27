#include "LocalAudio.h"
#include <algorithm>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <mmsystem.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <shlwapi.h>

namespace LocalAudio
{
using Microsoft::WRL::ComPtr;

bool replaceChart(const wchar_t* temp,const wchar_t* finalPath)
{
    return MoveFileExW(temp,finalPath,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
}
std::wstring choose(void* parent)
{
    wchar_t file[32768]={};
    OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof(dialog);
    dialog.hwndOwner=static_cast<HWND>(parent);
    dialog.lpstrFilter=L"Музыка (WAV, MP3, FLAC, M4A, AAC, WMA)\0*.wav;*.mp3;*.flac;*.m4a;*.aac;*.wma\0";
    dialog.lpstrFile=file;dialog.nMaxFile=32768;
    dialog.lpstrTitle=L"Выбрать локальную запись";
    dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST;
    return GetOpenFileNameW(&dialog)?std::wstring(file):std::wstring();
}
struct MediaSession
{
    HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    HRESULT media=MFStartup(MF_VERSION,MFSTARTUP_LITE);
    ~MediaSession(){if(SUCCEEDED(media)) MFShutdown();if(SUCCEEDED(com)) CoUninitialize();}
};

bool decode(const wchar_t* path,Clip& result,std::wstring& error)
{
    error=L"Выберите аудиофайл в доступной папке на этом компьютере.";
    if(!path || !path[0] || PathIsUNCW(path) || PathIsURLW(path))return false;
    MediaSession session;
    if(FAILED(session.media)){error=L"Для воспроизведения нужен компонент Windows Media Foundation.";return false;}
    ComPtr<IStream> file;
    if(FAILED(SHCreateStreamOnFileEx(path,STGM_READ|STGM_SHARE_DENY_WRITE,0,FALSE,nullptr,&file)))return false;
    error=L"Проверьте кодек записи. Подойдёт WAV PCM с одной или двумя дорожками.";
    ComPtr<IMFByteStream> bytes;
    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFMediaType> out,actual;
    const DWORD stream=static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    if(FAILED(MFCreateMFByteStreamOnStreamEx(file.Get(),&bytes)) ||
       FAILED(MFCreateSourceReaderFromByteStream(bytes.Get(),nullptr,&reader)) ||
       FAILED(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS),FALSE)) ||
       FAILED(reader->SetStreamSelection(stream,TRUE)) ||
       FAILED(MFCreateMediaType(&out)) ||
       FAILED(out->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio)) ||
       FAILED(out->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_PCM)) ||
       FAILED(out->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16)) ||
       FAILED(reader->SetCurrentMediaType(stream,nullptr,out.Get())) ||
       FAILED(reader->GetCurrentMediaType(stream,&actual)))return false;
    UINT32 rate=0,channels=0,bits=0;
    actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,&rate);
    actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS,&channels);
    actual->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,&bits);
    if(rate<8000 || rate>192000 || channels<1 || channels>2 || bits!=16)return false;
    result.channels=int(channels);result.rate=int(rate);
    const size_t maximum=std::min<size_t>(size_t(rate)*channels*1200,128*1024*1024);
    int stalls=0;
    for(;;)
    {
        DWORD flags=0; ComPtr<IMFSample> sample;
        if(FAILED(reader->ReadSample(stream,0,nullptr,&flags,nullptr,&sample))||
           (flags&(MF_SOURCE_READERF_ERROR|MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)))return false;
        if(sample)
        {
            ComPtr<IMFMediaBuffer> buffer;
            if(FAILED(sample->ConvertToContiguousBuffer(&buffer)))return false;
            DWORD size=0;BYTE* src=nullptr;
            if(FAILED(buffer->Lock(&src,nullptr,&size)))return false;
            const size_t count=size/2;
            if(result.pcm.size()+count>maximum)
            {
                buffer->Unlock();
                error=L"Выберите фрагмент до 20 минут и до 256 МБ в формате PCM.";
                return false;
            }
            const auto* begin=reinterpret_cast<const int16_t*>(src);
            result.pcm.insert(result.pcm.end(),begin,begin+count);
            buffer->Unlock();
            stalls=0;
        }
        else if(++stalls>1024)return false;
        if(flags&MF_SOURCE_READERF_ENDOFSTREAM)break;
    }
    if(result.length()<.5){error=L"Выберите трек длиннее половины секунды.";return false;}
    error.clear();
    return true;
}

std::vector<std::wstring> sources()
{
    std::vector<std::wstring> names;
    for(UINT i=0;i<waveInGetNumDevs();++i)
    {
        WAVEINCAPSW caps{};
        if(waveInGetDevCapsW(i,&caps,sizeof(caps))==MMSYSERR_NOERROR)names.emplace_back(caps.szPname);
        else names.emplace_back(L"Аудиовход");
    }
    return names;
}
struct Input::Handle
{
    static constexpr int count=32;
    HWAVEIN device=nullptr;
    WAVEHDR buffers[count]{};
    int16_t samples[count][960]{};
    int next=0,prepared=0,rate=0,channels=0;
};
Input::~Input(){stop();}
int Input::rate()const{return active?active->rate:0;}
int Input::channels()const{return active?active->channels:0;}
void Input::stop()
{
    if(!active)return;
    if(active->device)
    {
        waveInReset(active->device);
        for(int i=0;i<active->prepared;++i)
            waveInUnprepareHeader(active->device,&active->buffers[i],sizeof(WAVEHDR));
        waveInClose(active->device);
    }
    delete active;
    active=nullptr;
}
bool Input::start(int device)
{
    stop();
    active=new Handle;
    Handle& h=*active;
    for(int sampleRate:{48000,44100})
    {
        for(int count:{2,1})
        {
            WAVEFORMATEX fmt{};
            fmt.wFormatTag=WAVE_FORMAT_PCM;fmt.nChannels=WORD(count);fmt.wBitsPerSample=16;
            fmt.nSamplesPerSec=sampleRate;fmt.nBlockAlign=WORD(count*2);fmt.nAvgBytesPerSec=sampleRate*count*2;
            if(waveInOpen(&h.device,device<0?WAVE_MAPPER:UINT(device),&fmt,0,0,CALLBACK_NULL)==MMSYSERR_NOERROR)
            {
                h.rate=sampleRate;h.channels=count;break;
            }
        }
        if(h.rate)break;
    }
    if(!h.rate){stop();return false;}
    for(int i=0;i<Handle::count;++i)
    {
        WAVEHDR& b=h.buffers[i];
        b.lpData=reinterpret_cast<LPSTR>(h.samples[i]);
        b.dwBufferLength=DWORD((h.rate/100)*2*h.channels);
        if(waveInPrepareHeader(h.device,&b,sizeof(WAVEHDR))!=MMSYSERR_NOERROR){stop();return false;}
        ++h.prepared;
        if(waveInAddBuffer(h.device,&b,sizeof(WAVEHDR))!=MMSYSERR_NOERROR){stop();return false;}
    }
    if(waveInStart(h.device)!=MMSYSERR_NOERROR){stop();return false;}
    return true;
}
bool Input::read(std::vector<int16_t>& data)
{
    data.clear();
    if(!active)return false;
    Handle& h=*active;
    // Буферы остаются у драйвера до WHDR_DONE. Обработка выполняется в игре.
    for(int i=0;i<Handle::count;++i)
    {
        WAVEHDR& b=h.buffers[h.next];
        if(!(b.dwFlags&WHDR_DONE))break;
        const auto* src=h.samples[h.next];
        const size_t size=std::min(b.dwBufferLength,b.dwBytesRecorded)/2;
        data.insert(data.end(),src,src+size);
        b.dwBytesRecorded=0;
        if(waveInAddBuffer(h.device,&b,sizeof(WAVEHDR))!=MMSYSERR_NOERROR){stop();return false;}
        h.next=(h.next+1)%Handle::count;
    }
    return true;
}

struct Player::Handle
{
    HWAVEOUT device=nullptr;
    WAVEHDR header{};
    int rate=0,channels=0;
    double origin=0,end=0;
};
Player::~Player(){stop();}
bool Player::play(Clip& clip,double start)
{
    stop();
    if(clip.frames()==0 || start<0 || start>=clip.length())return false;
    WAVEFORMATEX format{};
    format.wFormatTag=WAVE_FORMAT_PCM;format.nChannels=WORD(clip.channels);
    format.nSamplesPerSec=clip.rate;format.wBitsPerSample=16;
    format.nBlockAlign=WORD(2*clip.channels);
    format.nAvgBytesPerSec=clip.rate*format.nBlockAlign;
    active=new Handle;
    Handle& h=*active;
    if(waveOutOpen(&h.device,WAVE_MAPPER,&format,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR){stop();return false;}
    const int frame=int(start*clip.rate);
    h.origin=double(frame)/clip.rate;h.end=clip.length();
    h.rate=clip.rate;h.channels=clip.channels;
    h.header.lpData=reinterpret_cast<LPSTR>(clip.pcm.data()+frame*clip.channels);
    h.header.dwBufferLength=DWORD((clip.frames()-frame)*format.nBlockAlign);
    if(waveOutPrepareHeader(h.device,&h.header,sizeof(WAVEHDR))!=MMSYSERR_NOERROR ||
       waveOutWrite(h.device,&h.header,sizeof(WAVEHDR))!=MMSYSERR_NOERROR){stop();return false;}
    return true;
}
void Player::stop()
{
    if(!active)return;
    if(active->device)
    {
        waveOutReset(active->device);
        waveOutUnprepareHeader(active->device,&active->header,sizeof(WAVEHDR));
        waveOutClose(active->device);
    }
    delete active;active=nullptr;
}
double Player::seconds() const
{
    if(!active)return 0;
    if(active->header.dwFlags&WHDR_DONE)return active->end;
    MMTIME t{};t.wType=TIME_SAMPLES;
    if(waveOutGetPosition(active->device,&t,sizeof(t))!=MMSYSERR_NOERROR)return active->origin;
    if(t.wType==TIME_BYTES)return active->origin+double(t.u.cb)/(2*active->rate*active->channels);
    if(t.wType==TIME_MS)return active->origin+t.u.ms*.001;
    return active->origin+double(t.u.sample)/active->rate;
}
}
