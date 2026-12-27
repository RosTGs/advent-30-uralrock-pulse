#include "PulseScreen.h"

using ViewMode=EPulseView;
void APulseScreen::StopSignal()
{
    Pickup.stop();Guide.stop();DemoTune=false;HeardChord={};
    Detector.reset(Guitar::rate);Poly.reset(Guitar::rate);Strums.clear();Played.clear();Chunks.clear();
}
bool APulseScreen::StartSignal()
{
    StopSignal();SignalError.Empty();
    if(!Pickup.start(Device))
    {
        SignalError=TEXT("Выберите аудиовход и проверьте доступ к микрофону в Windows.");
        return false;
    }
    Channel=FMath::Min(Channel,Pickup.channels()-1);
    Detector.reset(Pickup.rate());Poly.reset(Pickup.rate());
    LastInput=FPlatformTime::Seconds();
    return true;
}
void APulseScreen::OpenTuner()
{
    if(View!=ViewMode::Tuner && View!=ViewMode::Hear)Previous=View;
    View=ViewMode::Tuner;Status.Empty();
    Player.stop();StopSignal();Sources.Reset();
    for(const auto& Name:LocalAudio::sources())Sources.Add(Name.c_str());
    if(!Sources.IsValidIndex(Device))Device=-1;
    Target=-1;
}
void APulseScreen::CloseTuner()
{
    StopSignal();View=Previous;Status.Empty();SignalError.Empty();
}
void APulseScreen::Example(int Row)
{
    Guide.stop();GuideClip.channels=1;GuideClip.rate=Guitar::rate;
    const bool All=Row<0;
    GuideClip.pcm.assign((All?6:1)*Guitar::rate*3/2,0);
    for(int I=0;I<(All?6:1);++I)
    {
        const int R=All?5-I:Row;
        Guitar::addPluck(GuideClip.pcm,1.5*I+.04,Guitar::hz(Guitar::open[R]),1.26,.68);
    }
    if(!Guide.play(GuideClip,0)){Message(TEXT("Проверьте устройство вывода звука Windows."));DemoTune=false;return;}
    GenIndex=0;
    if(DemoTune)Detector.reset(Guitar::rate);
}
void APulseScreen::ChordExample()
{
    StopSignal();SignalError.Empty();
    const auto Exercise=FPulseSong::Practice(true);
    MakeGuide(*Exercise);
    GuideClip.pcm.swap(DemoSamples);
    DemoSamples.clear();
    GenIndex=0;
    DemoTune=Guide.play(GuideClip,0.);
    if(!DemoTune)Message(TEXT("Проверьте устройство вывода звука Windows."));
}
void APulseScreen::MakeGuide(const FPulseSong& Piece)
{
    // Показ подаёт синтезированный сигнал в анализатор отдельно от фонограммы.
    const auto& Clip=Piece.Clip;
    const int Count=int(std::round(Clip.length()*Guitar::rate));
    DemoSamples.assign(Count,0);
    const auto& Notes=Piece.Map.notes;
    for(size_t I=0;I<Notes.size();)
    {
        const auto End=PulseRhythm::endGroup(Piece.Map,I);
        const double Gap=End<Notes.size()?Notes[End].time-Notes[I].time:.75;
        // Оставляем окно для определения высоты и короткую паузу перед следующим ударом.
        const double Duration=std::min(.71,std::max(.055,Gap-(Gap<.19?.030:.055)));
        const int CountInChord=int(End-I);
        for(size_t J=I;J<End;++J)
        {
            const auto& N=Notes[J];
            const double Roll=CountInChord>1?.003*(5-N.lane):0;
            Guitar::addPluck(DemoSamples,N.time+Roll,Guitar::hz(N.midi),Duration-Roll,(N.accent?.85:.72)/CountInChord);
        }
        I=End;
    }
    GuideClip.rate=Guitar::rate;GuideClip.channels=1;GuideClip.pcm.resize(Count);
    for(int I=0;I<Count;++I)
    {
        const int Frame=std::min(Clip.frames()-1,int(int64(I)*Clip.rate/Guitar::rate));
        const int Original=Clip.pcm[Frame*Clip.channels];
        GuideClip.pcm[I]=int16_t(std::clamp(int(Original*.40+DemoSamples[I]*.82),-32768,32767));
    }
}
void APulseScreen::Judge(const Guitar::Pick& Pick,double Time)
{
    if(Time<-.145 || Paused)return;
    const auto& Tone=Pick.tone;
    const auto& Map=Song->Map;
    const int Value=Round.strike(Map,Time,Tone.midi,Tone.deviation);
    if(!TestCase.IsEmpty())
        UE_LOG(LogTemp,Display,TEXT("GUITAR_PICK at=%.4f midi=%d cents=%.2f grade=%d"),Time,Tone.midi,Tone.deviation,Value);
    const double Now=FPlatformTime::Seconds();
    LastRow=Guitar::suggest(Tone.midi).row;
    if(Value)
    {
        double Best=.146;
        for(size_t I=Round.cursor;I<Map.notes.size() && Map.notes[I].time<=Time+.145;++I)
        {
            const auto& N=Map.notes[I];
            const double Gap=std::abs(N.time-Time);
            if(Round.grade[I]>0 && N.midi==Tone.midi && Gap<Best){LastRow=N.lane;Best=Gap;}
        }
    }
    LitRows=1<<LastRow;MissingRows=0;FlashUntil=Now+.24;
    Feedback=Value==2?TEXT("ТОЧНО"):TEXT("В РИТМ");
    if(!Value)
    {
        const PulseRhythm::Note* Closest=nullptr;
        double Distance=.4;
        const size_t Begin=Round.cursor>0?Round.cursor-1:0;
        for(size_t I=Begin;I<Map.notes.size() && Map.notes[I].time<=Time+.4;++I)
        {
            const auto& N=Map.notes[I];
            const double Gap=std::abs(Time-N.time);
            if(Round.grade[I]<=0 && Gap<Distance){Closest=&N;Distance=Gap;}
        }
        if(!Closest)Feedback=TEXT("ЛИШНИЙ ЩИПОК");
        else if(Distance>.145)Feedback=Time<Closest->time?TEXT("РАНО"):TEXT("ПОЗДНО");
        else if(Closest->midi!=Tone.midi)Feedback=FString::Printf(TEXT("НУЖНА  %s"),*PitchLetter(Closest->midi));
        else Feedback=Tone.deviation>0?TEXT("ВЫШЕ НОТЫ"):TEXT("НИЖЕ НОТЫ");
    }
    FeedbackUntil=Now+.34;
}
void APulseScreen::ReadSignal(double Now)
{
    Strums.clear();Played.clear();
    const bool Stage=View==ViewMode::Stage;
    const bool Hear=View==ViewMode::Hear;
    if(!Stage && Guide.running() && !DemoTune && Guide.seconds()>=GuideClip.length())Guide.stop();
    if(Stage && Demo)
    {
        if(Position<0)return;
        const int End=std::min(int(DemoSamples.size()),int(Position*Guitar::rate));
        if(End>GenIndex)
        {
            Poly.process(DemoSamples.data()+GenIndex,End-GenIndex,1,0,Strums);
            GenIndex=End;
        }
    }
    else if(DemoTune && Guide.running())
    {
        const int End=FMath::Min(GuideClip.frames(),int(Guide.seconds()*Guitar::rate));
        if(End>GenIndex)
        {
            if(Hear)Poly.process(GuideClip.pcm.data()+GenIndex,End-GenIndex,1,0,Strums);
            else Detector.process(GuideClip.pcm.data()+GenIndex,End-GenIndex,1,0,Played);
        }
        GenIndex=End;
        if(End>=GuideClip.frames()-1)
        {
            if(Hear){Guide.stop();DemoTune=false;}
            else StopSignal();
        }
    }
    else if(Pickup.running())
    {
        const bool Ok=Pickup.read(Chunks);
        if(!Chunks.empty())LastInput=Now;
        if(!Ok || Now-LastInput>1.5)
        {
            StopSignal();SignalError=TEXT("Проверьте подключение аудиовхода.");
            if(Stage){Dispatch(EPulseCmd::Pause);Message(SignalError);}
            return;
        }
        if(Stage || Hear)Poly.process(Chunks.data(),int(Chunks.size())/Pickup.channels(),Pickup.channels(),Channel,Strums);
        else Detector.process(Chunks.data(),int(Chunks.size())/Pickup.channels(),Pickup.channels(),Channel,Played);
    }
    for(const auto& Entry:Strums)
    {
        if(Hear)
        {
            HeardChord=Entry.chord;
            if(!TestCase.IsEmpty())
                UE_LOG(LogTemp,Display,TEXT("CHORD_HEARD t=%.3f chord=%s notes=%s"),Entry.when,*ChordName(HeardChord),*ToneList(HeardChord));
            continue;
        }
        const double T=Position-(Poly.time()-Entry.when)-(Demo?0:Delay*.001);
        JudgeStrum(Entry.chord,T);
    }
    for(const auto& Pick:Played)
    {
        if(DemoTune && !TestCase.IsEmpty())
        {
            if(TestNotes<6 && Pick.tone.midi==Guitar::open[5-TestNotes])++TestNotes;
            UE_LOG(LogTemp,Display,TEXT("GUITAR_TUNER midi=%d hz=%.3f cents=%.2f"),Pick.tone.midi,Pick.tone.frequency,Pick.tone.deviation);
        }
    }
}

void APulseScreen::JudgeStrum(const Guitar::Chord& Chord,double Time)
{
    if(Time<-.145 || Paused || !Chord.count)return;
    const auto& Map=Song->Map;
    HeardChord=Chord;
    LastSound=ChordName(Chord);
    if(Chord.count==1 && !TotalChords)
    {
        Judge({Time,Chord.tones[0]},Time);
        return;
    }
    const auto Match=Round.strum(Map,Time,Chord);
    LitRows=Match.rows;MissingRows=Match.missing;
    FlashUntil=FPlatformTime::Seconds()+.45;FeedbackUntil=FlashUntil;
    if(Match.complete())
    {
        if(Match.total>1)++FullChords;
        Feedback=Match.grade==2?TEXT("ТОЧНО"):TEXT("В РИТМ");
    }
    else if(Match.total==0)Feedback=TEXT("МИМО РИТМА");
    else if(!MissingRows && !Match.other)Feedback=TEXT("СЫГРАЙТЕ ВМЕСТЕ");
    else if(Match.other>0)
        Feedback=FString::Printf(TEXT("ЛИШНЯЯ  %s"),*PitchLetter(Match.bad));
    else
    {
        FString Missing;
        for(int R=5;R>=0;--R)if(MissingRows&(1<<R))
        {
            if(!Missing.IsEmpty())Missing+=TEXT(", ");
            Missing+=FString::FromInt(R+1);
        }
        Feedback=FString::Printf(TEXT("ДОБАВЬТЕ  %s"),*Missing);
    }
    if(!TestCase.IsEmpty())
        UE_LOG(LogTemp,Display,TEXT("GUITAR_STRUM t=%.4f heard=%s notes=%s right=%d/%d other=%d"),
            Time,*LastSound,*ToneList(Chord),Match.right,Match.total,Match.other);
}
