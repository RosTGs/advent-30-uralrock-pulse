#include "SongFile.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"

namespace
{
using FDoc=TSharedPtr<FJsonObject>;
FDoc ReadDocument(const FString& Folder)
{
    FString Text;
    const FString File=Folder/TEXT("chart.json");
    FDoc Doc;
    if(IFileManager::Get().FileSize(*File)>16*1024*1024 ||
        !FFileHelper::LoadFileToString(Text,*File) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Doc) || !Doc)return nullptr;
    return Doc;
}
bool ReadProperties(const FDoc& Doc, FPulseSong& Song)
{
    using namespace PulseRhythm;
    FString File,Schema;
    auto& Map=Song.Map;
    const TArray<TSharedPtr<FJsonValue>>* Items=nullptr;
    if(!Doc || !Doc->TryGetStringField(TEXT("schema"),Schema) || (Schema!=TEXT("pulse/1") && Schema!=TEXT("pulse/2")) ||
       !Doc->TryGetStringField(TEXT("title"),Song.Title) || Song.Title.Len()>512 ||
       !Doc->TryGetStringField(TEXT("audio"),File) || File!=FPaths::GetCleanFilename(File) ||
       !File.StartsWith(TEXT("recording.")) || File.Contains(TEXT(":")) ||
       !Doc->TryGetStringField(TEXT("pcmHash"),Song.Digest) ||
       !Doc->TryGetNumberField(TEXT("bpm"),Map.bpm) || !(Map.bpm>=30 && Map.bpm<=300) ||
       !Doc->TryGetNumberField(TEXT("firstBeatSec"),Map.first) || !(Map.first>=0 && Map.first<1200) ||
       !Doc->TryGetArrayField(TEXT("notes"),Items) || Items->Num()>50000)return false;
    Song.Legacy=Schema==TEXT("pulse/1");
    Song.Audio=Song.Folder/File;
    Doc->TryGetBoolField(TEXT("draft"),Song.Draft);
    Doc->TryGetNumberField(TEXT("pulseConfidence"),Map.confidence);
    Doc->TryGetNumberField(TEXT("division"),Song.Division);
    if(Song.Division!=4 && Song.Division!=8 && Song.Division!=16 && Song.Division!=0)Song.Division=8;
    for(const auto& Item:*Items)
    {
        if(!Item || Item->Type!=EJson::Object)return false;
        const auto Obj=Item->AsObject();
        Note N;
        if(!Obj || !Obj->TryGetNumberField(TEXT("timeSec"),N.time) || !(N.time>=0 && N.time<1200) ||
            !Obj->TryGetBoolField(TEXT("accent"),N.accent))return false;
        if(Obj->HasField(TEXT("midi")) && (!Obj->TryGetNumberField(TEXT("midi"),N.midi)||N.midi<0||N.midi>127))return false;
        if(Song.Legacy)
        {
            int L=0;
            if(!Obj->TryGetNumberField(TEXT("lane"),L) || L<0 || L>3)return false;
            if(N.midi>=40 && N.midi<=88)
            {
                const auto P=Guitar::suggest(N.midi);N.place(P.row,P.fret);
            }
            else {N.place(5-L,0);N.suggested=true;}
        }
        else
        {
            int String=0,Fret=0;
            if(!Obj->TryGetNumberField(TEXT("string"),String) || String<1 || String>6 ||
               !Obj->TryGetNumberField(TEXT("fret"),Fret) || Fret<0 || Fret>Guitar::frets ||
               N.midi!=Guitar::open[String-1]+Fret)return false;
            N.place(String-1,Fret);
            Obj->TryGetBoolField(TEXT("suggested"),N.suggested);
        }
        Obj->TryGetNumberField(TEXT("durationSec"),N.duration);
        if(!(N.duration>=0 && N.duration<=1200))return false;
        Map.notes.push_back(N);
    }
    std::sort(Map.notes.begin(),Map.notes.end(),earlier);
    return true;
}
}

FString FPulseSong::ReadTitle(const FString& Folder)
{
    FDoc Doc=ReadDocument(Folder);
    FString Title;
    if(Doc)Doc->TryGetStringField(TEXT("title"),Title);
    return Title.IsEmpty()?TEXT("Проверить карту"):Title;
}

TSharedPtr<FPulseSong> FPulseSong::Load(const FString& Path,bool bChart)
{
    auto Song=MakeShared<FPulseSong>();
    if(bChart)
    {
        Song->Folder=Path;
        if(!ReadProperties(ReadDocument(Path),*Song))
        {
            Song->Error=TEXT("Проверьте формат этой карты или выберите другую запись.");
            return Song;
        }
    }
    else
    {
        Song->Title=FPaths::GetBaseFilename(Path);
        Song->Audio=Path;
    }
    FString Filename=FPaths::ConvertRelativePathToFull(Song->Audio);
    FPaths::MakePlatformFilename(Filename);
    std::wstring Reason;
    if(!LocalAudio::decode(*Filename,Song->Clip,Reason))
    {
        Song->Error=Reason.c_str();
        return Song;
    }
    const auto& Clip=Song->Clip;
    FString Hash=FSHA1::HashBuffer(Clip.pcm.data(),Clip.pcm.size()*sizeof(int16_t)).ToString();
    if(bChart && (Hash!=Song->Digest || Song->Map.first>=Clip.length() ||
        (!Song->Map.notes.empty() && Song->Map.notes.back().time>=Clip.length())))
    {
        Song->Error=TEXT("Проверьте соответствие фонограммы и карты.");
        return Song;
    }
    Song->Digest=Hash;
    Song->Peaks=PulseRhythm::extract(Clip.pcm.data(),Clip.frames(),Clip.rate,Clip.channels);
    if(!bChart)
    {
        Song->Map=PulseRhythm::draft(Song->Peaks.attacks);
        auto& Notes=Song->Map.notes;
        while(!Notes.empty() && Notes.back().time>=Clip.length()) Notes.pop_back();
        if(Song->Map.first>=Clip.length())Song->Map.first=0;
    }
    if(!bChart || Song->Legacy)
    {
        std::vector<PulseRhythm::Note> More;
        auto& Notes=Song->Map.notes;
        Guitar::Chord Previous;
        double LastAttack=-1.;
        auto Energy=[&](int Start,int Channel)
        {
            double Sum=0;
            const int Width=Clip.rate/25;
            for(int J=Start;J<Start+Width;++J)
            {
                const double Value=Clip.pcm[J*Clip.channels+Channel];
                Sum+=Value*Value;
            }
            return Sum;
        };
        for(size_t I=0;I<Notes.size();++I)
        {
            auto& N=Notes[I];
            if(!N.suggested)continue;
            const int From=int((N.time+.012)*Clip.rate);
            const int Duration=std::min(Clip.frames()-From,int(Clip.rate*.12));
            const bool Space=(I+1>=Notes.size() || Notes[I+1].time-N.time>.14) &&
                             (!I || N.time-Notes[I-1].time>.035);
            if(Space && Duration>=Clip.rate/10)
            {
                auto Tones=Guitar::listen(Clip.pcm.data()+From*Clip.channels,Duration,Clip.rate,Clip.channels);
                const int Channel=Clip.channels==2 && !Tones.count ? 1 : 0;
                if(Channel)Tones=Guitar::listen(Clip.pcm.data()+From*2+1,Duration,Clip.rate,2);
                // В смешанной записи расширяем только согласованные созвучия.
                if(Tones.count>=2 && Notes.size()+More.size()+Tones.count<=50000 &&
                    (Tones.count==2 || !Tones.name().empty()))
                {
                    // Биения затухающего созвучия создают всплески энергии в отдельных полосах.
                    // Для повторного удара ищем рост общего уровня вокруг атаки.
                    const int Before=From-Clip.rate*6/100;
                    if(!Song->Legacy && Before>=0 && N.time-LastAttack<.65 && Previous.same(Tones) &&
                       Energy(From,Channel)<Energy(Before,Channel)*1.12)
                    {
                        N.midi=-1;
                        continue;
                    }
                    LastAttack=N.time;Previous=Tones;
                    const auto Shape=Tones.fingering();
                    bool IsFirst=true;
                    for(int R=0;R<6;++R)if(Shape[R]>=0)
                    {
                        auto Item=N;
                        Item.place(R,Shape[R]);
                        if(IsFirst)N=Item;
                        else More.push_back(Item);
                        IsFirst=false;
                    }
                    continue;
                }
            }
            Previous={};
            const int Count=std::min(Clip.frames()-From,int(Clip.rate*.075));
            if(Count<Clip.rate/30)continue;
            auto Reading=Guitar::measure(Clip.pcm.data()+From*Clip.channels,Count,Clip.rate,Clip.channels);
            if(Clip.channels==2 && !Reading.valid())
                Reading=Guitar::measure(Clip.pcm.data()+From*2+1,Count,Clip.rate,2);
            if(Reading.clarity>=.84 && Reading.midi>=40 && Reading.midi<=88 && std::abs(Reading.deviation)<=40)
            {
                const auto P=Guitar::suggest(Reading.midi);
                N.place(P.row,P.fret);
            }
        }
        Notes.erase(std::remove_if(Notes.begin(),Notes.end(),[](const auto& Item){return Item.midi<0;}),Notes.end());
        Notes.insert(Notes.end(),More.begin(),More.end());
        std::sort(Song->Map.notes.begin(),Song->Map.notes.end(),PulseRhythm::earlier);
        if(Song->Legacy)
        {
            Song->Title+=TEXT(" · гитара");
            Song->Draft=true;
            Song->Folder.Empty();
        }
    }
    return Song;
}

TSharedPtr<FPulseSong> FPulseSong::Practice(bool Chords)
{
    auto Song=MakeShared<FPulseSong>();
    Song->Title=TEXT("Шесть струн");
    Song->Exercise=true;Song->Draft=false;
    Song->Map.bpm=96;Song->Map.first=.5;
    Song->Clip.rate=Guitar::rate;Song->Clip.channels=1;
    Song->Clip.pcm.resize(Guitar::rate*16);
    if(Chords)
    {
        Song->Title=TEXT("Аккорды · первые смены");
        // Слева направо — от шестой струны к первой. X означает глушение.
        const char* Shapes[]={"022000","320003","x32010","xx0232","x02210","xx0231","022100","x02020","x32010","xx0232","320003","022000"};
        int Step=0;
        for(auto Shape:Shapes)
        {
            const double When=.5+Step*1.25;
            for(int R=0;R<6;++R)if(Shape[5-R]!='x')
            {
                const int F=Shape[5-R]-'0';
                Song->Map.notes.push_back({When,R,Step%4==0,Guitar::open[R]+F,0,F});
            }
            Guitar::addPluck(Song->Clip.pcm,When,880.,.055,.15);
            Guitar::addPluck(Song->Clip.pcm,When+.625,660.,.050,.10);
            ++Step;
        }
        return Song;
    }
    const Guitar::Position Steps[]={{5,0},{5,3},{5,5},{4,0},{4,2},{4,3},{3,0},{3,2},
        {3,4},{2,0},{2,2},{2,4},{1,0},{1,1},{1,3},{0,0},{0,3},{0,5},{0,7},{0,12},
        {1,8},{2,7},{3,5},{5,0}};
    int I=0;
    for(const auto& P:Steps)
    {
        const double Time=.5+.625*I;
        const bool Accent=I%4==0;
        Song->Map.notes.push_back({Time,P.row,Accent,P.midi(),0,P.fret});
        Guitar::addPluck(Song->Clip.pcm,Time,Accent?880.:660.,.055,.16);
        ++I;
    }
    return Song;
}

bool FPulseSong::Save(const FString& Library)
{
    if(Exercise){Error=TEXT("Откройте свою запись для сохранения карты.");return false;}
    auto& Files=IFileManager::Get();
    const bool bNew=Folder.IsEmpty();
    const FString Dest=bNew?Library/FGuid::NewGuid().ToString(EGuidFormats::Digits):Folder;
    const FString Name=bNew?TEXT("recording.")+FPaths::GetExtension(Audio).ToLower():FPaths::GetCleanFilename(Audio);
    const FString Target=Dest/Name;
    Error=TEXT("Проверьте доступ к записи и свободное место в папке карт.");
    if(bNew)
    {
        if(!Files.MakeDirectory(*Dest,true))return false;
        if(Files.Copy(*Target,*Audio,false,false,false)!=COPY_OK)
        {
            Files.Delete(*Target,false);
            Files.DeleteDirectory(*Dest,false,false);
            return false;
        }
    }
    auto Doc=MakeShared<FJsonObject>();
    Doc->SetStringField(TEXT("schema"),TEXT("pulse/2"));
    Doc->SetStringField(TEXT("title"),Title);
    Doc->SetStringField(TEXT("audio"),Name);
    Doc->SetStringField(TEXT("pcmHash"),Digest);
    Doc->SetNumberField(TEXT("bpm"),Map.bpm);
    Doc->SetNumberField(TEXT("firstBeatSec"),Map.first);
    Doc->SetNumberField(TEXT("pulseConfidence"),Map.confidence);
    Doc->SetNumberField(TEXT("division"),Division);
    Doc->SetBoolField(TEXT("draft"),Draft);
    TArray<TSharedPtr<FJsonValue>> Items;
    for(const auto& N:Map.notes)
    {
        auto O=MakeShared<FJsonObject>();
        O->SetNumberField(TEXT("timeSec"),N.time);O->SetNumberField(TEXT("string"),N.lane+1);
        O->SetNumberField(TEXT("fret"),N.fret);
        if(N.suggested)O->SetBoolField(TEXT("suggested"),true);
        O->SetBoolField(TEXT("accent"),N.accent);
        if(N.midi>=0)O->SetNumberField(TEXT("midi"),N.midi);
        if(N.duration>0)O->SetNumberField(TEXT("durationSec"),N.duration);
        Items.Add(MakeShared<FJsonValueObject>(O));
    }
    Doc->SetArrayField(TEXT("notes"),Items);
    FString Serialized;
    const FString Temp=Dest/TEXT("chart.tmp"), Final=Dest/TEXT("chart.json");
    if(!FJsonSerializer::Serialize(Doc,TJsonWriterFactory<>::Create(&Serialized)) ||
        !FFileHelper::SaveStringToFile(Serialized,*Temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
        !LocalAudio::replaceChart(*Temp,*Final))
    {
        Files.Delete(*Temp,false);
        if(bNew){Files.Delete(*Target,false);Files.DeleteDirectory(*Dest,false,false);}
        return false;
    }
    Folder=Dest;Audio=Target;Error.Empty();Legacy=false;
    return true;
}
