#include "PulseScreen.h"
#include "InputKeyEventArgs.h"
#include "Async/Async.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/CompositeFont.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "UnrealClient.h"

using namespace PulseRhythm;
using ECmd=EPulseCmd;
using EView=EPulseView;
APulseMode::APulseMode()
{
    HUDClass=APulseScreen::StaticClass();
    PlayerControllerClass=APulseController::StaticClass();
    DefaultPawnClass=nullptr;
}
void APulseController::BeginPlay()
{
    Super::BeginPlay();
    bShowMouseCursor=true;
    FInputModeGameAndUI Mode;
    Mode.SetHideCursorDuringCapture(false);
    Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    SetInputMode(Mode);
}
bool APulseController::InputKey(const FInputKeyEventArgs& Event)
{
    if(auto* Screen=Cast<APulseScreen>(GetHUD()))
        if(Screen->OnInput(Event.Key,Event.Event))return true;
    return Super::InputKey(Event);
}
void APulseScreen::BeginPlay()
{
    Super::BeginPlay();
    PrimaryActorTick.bCanEverTick=true;
    Type=NewObject<UFont>(this);
    Type->FontCacheType=EFontCacheType::Runtime;
    for(auto Face:{TEXT("Regular"),TEXT("Bold"),TEXT("Black"),TEXT("BlackItalic")})
    {
        Type->GetMutableInternalCompositeFont().DefaultTypeface.Fonts.Emplace(FName(Face),FPaths::EngineContentDir()/TEXT("Slate/Fonts")/
            FString::Printf(TEXT("Roboto-%s.ttf"),Face),EFontHinting::Default,EFontLoadingPolicy::LazyLoad);
    }
    const FString Art=FPaths::ProjectContentDir()/TEXT("Art/Ridge.png");
    TArray<uint8> Bytes;
    if(FFileHelper::LoadFileToArray(Bytes,*Art))Ridge=FImageUtils::ImportBufferAsTexture2D(Bytes);
    if(!FParse::Value(FCommandLine::Get(),TEXT("PulseLibrary="),Library))
        Library=FPaths::ProjectSavedDir()/TEXT("UserMusic");
    Library=FPaths::ConvertRelativePathToFull(Library);
    FPaths::NormalizeDirectoryName(Library);
    FParse::Value(FCommandLine::Get(),TEXT("PulseCheck="),TestCase);
    FParse::Value(FCommandLine::Get(),TEXT("PulseTestDir="),TestFolder);
    FParse::Value(FCommandLine::Get(),TEXT("PulseFile="),TestFile);
    if((TestCase==TEXT("edit") || TestCase==TEXT("play")) && !TestFolder.IsEmpty())
    {
        TestFolder=FPaths::ConvertRelativePathToFull(TestFolder);
        Library=TestFolder/TEXT("Cards"); TestAt=FPlatformTime::Seconds()+1.6;
    }
    else TestCase.Empty();
    Scan();
    UE_LOG(LogTemp,Display,TEXT("PULSE_START artwork=%d charts=%d"),Ridge?1:0,Folders.Num());
    if(!TestFile.IsEmpty() && TestCase.IsEmpty())Load(TestFile,false);
}
void APulseScreen::EndPlay(const EEndPlayReason::Type Reason)
{
    Player.stop();StopSignal();
    if(Pending.IsValid())Pending.Wait();
    Super::EndPlay(Reason);
}
void APulseScreen::Scan()
{
    Offset=0;
    Folders.Reset();Titles.Reset();
    IFileManager::Get().FindFiles(Folders,*(Library/TEXT("*")),false,true);
    Folders.RemoveAll([&](const FString& S){return !FPaths::FileExists(Library/S/TEXT("chart.json"));});
    Folders.Sort([&](const FString& A,const FString& B)
    {
        return IFileManager::Get().GetTimeStamp(*(Library/A/TEXT("chart.json")))>
               IFileManager::Get().GetTimeStamp(*(Library/B/TEXT("chart.json")));
    });
    for(const auto& Folder:Folders)Titles.Add(FPulseSong::ReadTitle(Library/Folder));
}
void APulseScreen::Message(const FString& Text)
{
    Status=Text;StatusUntil=FPlatformTime::Seconds()+4.5;
}
void APulseScreen::Load(const FString& Path,bool bChart)
{
    Player.stop();Status.Empty();
    Pending=Async(EAsyncExecution::Thread,[Path,bChart](){return FPulseSong::Load(Path,bChart);});
}
void APulseScreen::CompleteLoad()
{
    auto Loaded=Pending.Get();
    Pending=TFuture<TSharedPtr<FPulseSong>>();
    if(!Loaded->Error.IsEmpty()){Message(Loaded->Error);return;}
    Song=MoveTemp(Loaded);
    View=EView::Editor;
    Position=0;WindowStart=0;Span=8;
    Past.Reset();Future.Reset();Selected=-1;
    Dragging=Seeking=Changed=false;
    Dirty=Song->Folder.IsEmpty();
    if(Song->Legacy)Message(TEXT("Старая карта открыта как гитарная копия. Сохраните её после проверки."));
    if(Song->Map.notes.empty())Message(TEXT("Поставьте ноты вручную щелчками по струнам."));
    UE_LOG(LogTemp,Display,TEXT("PULSE_CHART new=%d bpm=%.3f first=%.4f events=%d seconds=%.3f"),
        Dirty,Song->Map.bpm,Song->Map.first,int(Song->Map.notes.size()),Song->Clip.length());
}
bool APulseScreen::Save()
{
    if(!Song->Save(Library)){Message(Song->Error);return false;}
    Dirty=false;Message(TEXT("Карта и трек сохранены на компьютере"));
    UE_LOG(LogTemp,Display,TEXT("PULSE_SAVED notes=%d"),int(Song->Map.notes.size()));
    return true;
}
void APulseScreen::ReadMouse()
{
    float X,Y;
    if(PlayerOwner && PlayerOwner->GetMousePosition(X,Y))
        Mouse=FVector2D((X-Left)/Scale,(Y-Top)/Scale);
}
double APulseScreen::WidthInTime() const{return FMath::Min(Span,Song->Clip.length());}
double APulseScreen::AtMouse() const{return WindowStart+FMath::Clamp((Mouse.X-128)/1416.,0.,1.)*WidthInTime();}
double APulseScreen::Snapped(double Time) const
{
    return FMath::Clamp(Song->Map.snap(Time,Shift?0:Song->Division),0.,Song->Clip.length()-.001);
}
int APulseScreen::Lane() const{return FMath::Clamp(FMath::FloorToInt((Mouse.Y-368)/48),0,5);}
double APulseScreen::NoteWidth() const
{
    const double Step=60./Song->Map.bpm/FMath::Max(Song->Division/4,1);
    return FMath::Clamp(1416*Step/WidthInTime()*.72,12.,52.);
}
int APulseScreen::Nearest() const
{
    const int Row=Lane();
    const double Range=WidthInTime();
    const double Width=NoteWidth();
    double Limit=Width*.5+2;
    int Id=-1;
    for(int I=0;I<int(Song->Map.notes.size());I++)
    {
        const auto& N=Song->Map.notes[I];
        if(N.time<WindowStart || N.time>WindowStart+Range)continue;
        const double Center=FMath::Clamp((N.time-WindowStart)*1416/Range,Width*.5,1416.-Width*.5);
        const double Dist=FMath::Abs(Mouse.X-128-Center);
        if(Row==N.lane && Dist<=Limit){Id=I;Limit=Dist;}
    }
    return Id;
}
void APulseScreen::SortSelected()
{
    auto& Notes=Song->Map.notes;
    if(Selected<0 || Selected>=int(Notes.size()))return;
    const auto Moved=Notes[Selected];
    Notes.erase(Notes.begin()+Selected);
    Notes.erase(std::remove_if(Notes.begin(),Notes.end(),[&](const Note& N){
        return N.lane==Moved.lane && std::abs(N.time-Moved.time)<.035;
    }),Notes.end());
    auto It=std::lower_bound(Notes.begin(),Notes.end(),Moved,earlier);
    Selected=int(It-Notes.begin());
    Notes.insert(It,Moved);
}
void APulseScreen::Record()
{
    if(Past.Num()>=50)Past.RemoveAt(0);
    Past.Add({Song->Map,Song->Draft,Selected});Future.Reset();
    Song->Draft=false;Dirty=true;
}
void APulseScreen::History(bool bRedo)
{
    auto& Source=bRedo?Future:Past;
    auto& Dest=bRedo?Past:Future;
    if(Source.IsEmpty())return;
    Dest.Add({Song->Map,Song->Draft,Selected});
    auto Item=Source.Pop();
    Song->Map=MoveTemp(Item.Chart);
    Song->Draft=Item.Draft;Selected=Item.Selected;Dirty=true;
}
void APulseScreen::MoveView(double Delta)
{
    WindowStart=FMath::Clamp(WindowStart+Delta,0.,Song->Clip.length()-WidthInTime());
}
bool APulseScreen::Sound()
{
    if(Player.play(Demo && View==EView::Stage?GuideClip:Song->Clip,Position))
    {
        ReadAt=FPlatformTime::Seconds();LastRead=Position;return true;
    }
    Message(TEXT("Проверьте устройство вывода звука Windows."));
    return false;
}
void APulseScreen::Seek(double NewTime)
{
    bool Resume=Player.running();
    Player.stop();
    Position=FMath::Clamp(NewTime,0.,Song->Clip.length()-.001);
    if(Resume)Sound();
}
void APulseScreen::BeginRound(bool bDemo)
{
    if(Song->Map.notes.empty()){Message(TEXT("Добавьте хотя бы одну ноту на шкалу."));return;}
    Player.stop();StopSignal();
    Demo=bDemo;
    if(Demo)MakeGuide(*Song);
    else if(!StartSignal())
    {
        if(Song->Exercise)
        {
            Song.Reset();Dirty=false;View=EView::Library;
        }
        else View=EView::Editor;
        OpenTuner();
        Message(SignalError);
        return;
    }
    View=EView::Stage;Paused=false;LastRow=-1;
    LitRows=MissingRows=FullChords=TotalChords=0;LastSound.Empty();FlashUntil=0;
    for(size_t I=0;I<Song->Map.notes.size();)
    {
        const auto End=PulseRhythm::endGroup(Song->Map,I);
        TotalChords+=End-I>1?1:0;I=End;
    }
    Position=-2;TrackEnd=-1;CountStart=FPlatformTime::Seconds();
    Round.reset(Song->Map.notes.size());Feedback.Empty();Status.Empty();
    GenIndex=0;
}
void APulseScreen::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    double Now=FPlatformTime::Seconds();
    if(Pending.IsValid() && Pending.IsReady())CompleteLoad();
    if(Dragging || Seeking){ReadMouse();Drag();}
    if(View==EView::Stage && !Paused && Position<0)
    {
        Position=Now-CountStart-2.;
        if(Position>=0)
        {
            Position=0;
            if(!Sound()){Dispatch(ECmd::Back);return;}
        }
    }
    if(Player.running())
    {
        Position=Player.seconds();
        if(Position>LastRead){LastRead=Position;ReadAt=Now;}
        if(Position>=Song->Clip.length()-.0001)
        {
            Player.stop();
            if(View==EView::Stage)TrackEnd=Now;
            else Position=Song->Clip.length();
        }
        else if(Now-ReadAt>2)
        {
            Dispatch(ECmd::Back);
            Message(TEXT("Выберите активное устройство вывода и повторите запуск."));
        }
        else if(View==EView::Editor && (Position>WindowStart+WidthInTime() || Position<WindowStart))
            MoveView(Position-WindowStart-.1*WidthInTime());
    }
    if(View==EView::Stage && !Paused && TrackEnd>=0)Position=Song->Clip.length()+(Now-TrackEnd);
    if(View==EView::Tuner || View==EView::Hear || (View==EView::Stage && !Paused))ReadSignal(Now);
    if(View==EView::Stage && !Paused)
    {
        int Was=Round.misses;
        // Оставляем время на анализ последнего щипка и буферизацию входа.
        const double Grace=.18+FMath::Max(0,Delay)*.001;
        Round.advance(Song->Map,Position-Grace);
        if(Was!=Round.misses && Now>=FeedbackUntil){Feedback=TEXT("ПРОПУСК");FeedbackUntil=Now+.25;}
        if(Position>=Song->Clip.length()+Grace+.155)
        {
            StopSignal();View=EView::Result;
            UE_LOG(LogTemp,Display,TEXT("PULSE_RESULT hits=%d misses=%d score=%d extra=%d chords=%d/%d"),Round.hits,Round.misses,Round.score,Round.extra,FullChords,TotalChords);
        }
    }
    if(!TestCase.IsEmpty() && Now>=TestAt)CheckWorkflow();
}

void APulseScreen::Dispatch(ECmd Cmd,int Index)
{
    if(Pending.IsValid())return;
    if(ConfirmAction!=ECmd::None)
    {
        if(Cmd==ECmd::Cancel){ConfirmAction=ECmd::None;return;}
        if(Cmd!=ECmd::Confirm && Cmd!=ECmd::Discard)return;
        if(Cmd==ECmd::Confirm && !Save())return;
        if(Cmd==ECmd::Discard && ConfirmAction==ECmd::Library)
        {
            Song.Reset();Past.Reset();Future.Reset();Selected=-1;Dirty=false;
        }
        Cmd=ConfirmAction; Index=ConfirmIndex;ConfirmAction=ECmd::None;
    }
    else if(Dirty && (Cmd==ECmd::Library || Cmd==ECmd::Import || Cmd==ECmd::Open || Cmd==ECmd::Exercise || Cmd==ECmd::ShowExercise || Cmd==ECmd::ChordExercise || Cmd==ECmd::ChordShow))
    {
        Player.stop();ConfirmAction=Cmd;ConfirmIndex=Index;return;
    }
    switch(Cmd)
    {
    case ECmd::Tune:OpenTuner();return;
    case ECmd::Hear:OpenTuner();View=EView::Hear;return;
    case ECmd::TuneBack:CloseTuner();return;
    case ECmd::Connect:
        if(Pickup.running()){StopSignal();SignalError.Empty();}
        else StartSignal();
        return;
    case ECmd::Source:
    {
        const bool Active=Pickup.running();
        StopSignal();SignalError.Empty();
        if(++Device>=Sources.Num())Device=-1;
        Channel=0;
        if(Active)StartSignal();
        return;
    }
    case ECmd::InputChannel:
        Channel=(Channel+1)%2;
        if(Pickup.running())
        {
            Channel=FMath::Min(Channel,Pickup.channels()-1);
            Detector.reset(Pickup.rate());Poly.reset(Pickup.rate());HeardChord={};
        }
        return;
    case ECmd::DelayDown:case ECmd::DelayUp:
        Delay=FMath::Clamp(Delay+(Cmd==ECmd::DelayUp?5:-5),-100,200);return;
    case ECmd::TuneTarget:
        Target=Index;if(DemoTune)Example(Target);return;
    case ECmd::ListenTone:
        Example(Target>=0?Target:Detector.pitch().valid()?Guitar::nearestOpen(Detector.pitch().frequency):5);
        return;
    case ECmd::TuneDemo:
        if(DemoTune)StopSignal();
        else if(View==EView::Hear)ChordExample();
        else {StopSignal();DemoTune=true;SignalError.Empty();Example(Target);}
        return;
    case ECmd::ChordExercise:case ECmd::ChordShow:
    case ECmd::ShowExercise:case ECmd::Exercise:
        Player.stop();StopSignal();
        Song=FPulseSong::Practice(Cmd==ECmd::ChordShow || Cmd==ECmd::ChordExercise);Dirty=false;Selected=-1;
        Past.Reset();Future.Reset();WindowStart=0;Position=0;
        BeginRound(Cmd==ECmd::ShowExercise || Cmd==ECmd::ChordShow);return;
    case ECmd::Library:
        Player.stop();StopSignal();Demo=false;Scan();View=EView::Library;Status.Empty();return;
    case ECmd::Open:
        if(Folders.IsValidIndex(Index))Load(Library/Folders[Index],true);
        return;
    case ECmd::Import:
    {
        Player.stop();
        auto Parent=FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);
        const auto Choice=LocalAudio::choose(const_cast<void*>(Parent));
        if(!Choice.empty())Load(Choice.c_str(),false);
        return;
    }
    case ECmd::Down:Offset=FMath::Min(Offset+1,FMath::Max(0,Titles.Num()-6));return;
    case ECmd::Up:Offset=FMath::Max(Offset-1,0);return;
    default:break;
    }
    if(!Song)return;
    auto& Map=Song->Map;
    switch(Cmd)
    {
    case ECmd::Back:
        Player.stop();StopSignal();Demo=false;
        if(Song->Exercise)
        {
            Song.Reset();Dirty=false;Scan();View=EView::Library;return;
        }
        if(View==EView::Stage || View==EView::Result)
        {
            Position=FMath::Clamp(Position,0.,Song->Clip.length()-.001);
            MoveView(Position-WindowStart-WidthInTime()*.5);
        }
        View=EView::Editor;break;
    case ECmd::Save:Save();break;
    case ECmd::Start:BeginRound(View==EView::Editor?false:Demo);break;
    case ECmd::Demonstrate:BeginRound(true);break;
    case ECmd::FretDown:case ECmd::FretUp:
        if(Selected>=0)
        {
            auto& N=Map.notes[Selected];
            Record();
            N.place(N.lane,FMath::Clamp(N.fret+(Cmd==ECmd::FretUp?1:-1),0,Guitar::frets));
        }
        break;
    case ECmd::Pause:
        if(TrackEnd>=0)break;
        if(Player.running())Position=Player.seconds();
        Player.stop();if(!Demo)StopSignal();Paused=true;break;
    case ECmd::Resume:
        if(!Demo && !StartSignal()){Message(SignalError);break;}
        if(Position<0)CountStart=FPlatformTime::Seconds()-2-Position;
        else if(!Sound()){Dispatch(ECmd::Back);break;}
        Paused=false;break;
    case ECmd::Listen:
        if(Player.running())Player.stop();
        else {if(Position>=Song->Clip.length()-.002)Position=0;Sound();}
        break;
    case ECmd::Home:Seek(0);WindowStart=0;break;
    case ECmd::BpmMinus:
    case ECmd::BpmPlus:
        Record();
        Map.bpm=FMath::Clamp(std::round(Map.bpm*10.)*.1+(Cmd==ECmd::BpmPlus?1:-1)*(Shift?.1:1.),30.,300.);
        break;
    case ECmd::FirstMinus:
    case ECmd::FirstPlus:
    case ECmd::Mark:
        Record();
        Map.first=FMath::Clamp(Cmd==ECmd::Mark?Position:Map.first+(Cmd==ECmd::FirstPlus?1:-1)*(Shift?.001:.010),0.,Song->Clip.length()-.001);
        break;
    case ECmd::Grid:
        Song->Division=Song->Division==0?4:Song->Division==4?8:Song->Division==8?16:0;
        Dirty=true;break;
    case ECmd::Undo:History(false);break;
    case ECmd::Redo:History(true);break;
    case ECmd::ZoomIn:
    case ECmd::ZoomOut:
    {
        double Center=FMath::Clamp(Position,WindowStart,WindowStart+WidthInTime());
        Span=FMath::Clamp(Span*(Cmd==ECmd::ZoomIn?.5:2.),1.,128.);
        MoveView(Center-WidthInTime()/2-WindowStart);break;
    }
    case ECmd::Forward:case ECmd::Rewind:MoveView(WidthInTime()*(Cmd==ECmd::Forward?.75:-.75));break;
    case ECmd::Accent:case ECmd::Remove:
        if(Selected<0)break;
        Record();
        if(Cmd==ECmd::Accent)Map.notes[Selected].accent=!Map.notes[Selected].accent;
        else {Map.notes.erase(Map.notes.begin()+Selected);Selected=-1;}
        break;
    default:break;
    }
}

void APulseScreen::Click(bool Right)
{
    if(Pending.IsValid())return;
    for(const auto& B:Buttons)if(B.Rect.IsInside(Mouse))
    {
        if(!Right)Dispatch(B.Action,B.Index);
        return;
    }
    if(View!=EView::Editor || ConfirmAction!=ECmd::None || Mouse.X<128 || Mouse.X>1544)return;
    if(Mouse.Y>=238 && Mouse.Y<368)
    {
        if(!Right){Player.stop();Seeking=true;Seek(AtMouse());}
        return;
    }
    if(Mouse.Y<368 || Mouse.Y>656)return;
    if(Control && !Right && Selected>=0)
    {
        const auto Base=Song->Map.notes[Selected];
        auto& All=Song->Map.notes;
        const int R=Lane();
        for(size_t I=0;I<All.size();++I)
            if(All[I].lane==R && std::abs(All[I].time-Base.time)<.001){Selected=int(I);return;}
        if(All.size()>=50000){Message(TEXT("Карта содержит 50 000 нот."));return;}
        Player.stop();Record();
        Selected=int(All.size());All.push_back({Base.time,R,Base.accent,Guitar::open[R]});
        SortSelected();
        return;
    }
    Selected=Nearest();
    if(Right){Dispatch(ECmd::Remove);return;}
    Player.stop();Dragging=true;PressPoint=Mouse;
    Changed=Selected<0;
    auto& Notes=Song->Map.notes;
    if(Changed)
    {
        if(Notes.size()>=50000){Dragging=false;Message(TEXT("Карта содержит 50 000 нот."));return;}
        Record();Selected=int(Notes.size());Notes.push_back({Snapped(AtMouse()),Lane(),false,Guitar::open[Lane()]});
    }
    PressOffset=Notes[Selected].time-AtMouse();
}
void APulseScreen::Drag()
{
    if(Seeking){Seek(AtMouse());return;}
    if(!Dragging || Selected<0 || (!Changed && (Mouse-PressPoint).SizeSquared()<9))return;
    if(!Changed){Record();Changed=true;}
    auto& N=Song->Map.notes[Selected];
    if(std::abs(Mouse.X-PressPoint.X)>=2)
        N.time=Snapped(AtMouse()+PressOffset);
    else N.time=FMath::Clamp(WindowStart+(PressPoint.X-128)/1416.*WidthInTime()+PressOffset,0.,Song->Clip.length()-.001);
    N.place(Lane(),N.fret);
}
void APulseScreen::Release()
{
    if(Dragging && Changed)SortSelected();
    Changed=Dragging=Seeking=false;
}

bool APulseScreen::OnInput(FKey Key,EInputEvent Event)
{
    if(Key==EKeys::LeftShift || Key==EKeys::RightShift){Shift=Event!=IE_Released;return false;}
    if(Key==EKeys::LeftControl || Key==EKeys::RightControl){Control=Event!=IE_Released;return false;}
    if(Key==EKeys::LeftMouseButton && Event==IE_Released)
    {
        ReadMouse();Drag();Release();return true;
    }
    if(Event!=IE_Pressed && Event!=IE_DoubleClick)return false;
    if(Pending.IsValid())return true;
    if(Dragging || Seeking)
    {
        if(Key==EKeys::LeftMouseButton || Key==EKeys::Escape)Release();
        if(Key!=EKeys::LeftMouseButton)return true;
    }
    if(Key==EKeys::LeftMouseButton || Key==EKeys::RightMouseButton)
    {
        ReadMouse();Click(Key==EKeys::RightMouseButton);return true;
    }
    if(ConfirmAction!=ECmd::None)
    {
        if(Key==EKeys::Escape)Dispatch(ECmd::Cancel);
        if(Key==EKeys::Enter)Dispatch(ECmd::Confirm);
        return true;
    }
    if(View==EView::Hear)
    {
        if(Key==EKeys::Escape)CloseTuner();
        else if(Key==EKeys::T)OpenTuner();
        else if(Key==EKeys::SpaceBar)Dispatch(ECmd::TuneDemo);
        else if(Key==EKeys::Enter)Dispatch(ECmd::Connect);
        return true;
    }
    if(View==EView::Tuner)
    {
        if(Key==EKeys::Escape || Key==EKeys::T)Dispatch(ECmd::TuneBack);
        else if(Key==EKeys::SpaceBar)Dispatch(ECmd::ListenTone);
        else if(Key==EKeys::Enter)Dispatch(ECmd::Connect);
        else
        {
            const FKey Numbers[]={EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,EKeys::Six};
            for(int I=0;I<6;++I)if(Key==Numbers[I])Dispatch(ECmd::TuneTarget,I);
        }
        return true;
    }
    if(Key==EKeys::T && (View==EView::Library || View==EView::Editor)){OpenTuner();return true;}
    if(View==EView::Library)
    {
        if(Key==EKeys::MouseScrollDown || Key==EKeys::Down)Dispatch(ECmd::Down);
        else if(Key==EKeys::MouseScrollUp || Key==EKeys::Up)Dispatch(ECmd::Up);
        else if(Key==EKeys::O || (Key==EKeys::Enter && Folders.IsEmpty()))Dispatch(ECmd::Import);
        else if(Key==EKeys::Enter)Dispatch(ECmd::Open,Offset);
        else if(Key==EKeys::Escape && Song)Dispatch(ECmd::Back);
        else return false;
        return true;
    }
    if(View==EView::Stage)
    {
        if(Key==EKeys::SpaceBar || Key==EKeys::Escape)Dispatch(Paused?ECmd::Resume:ECmd::Pause);
        else if(Key==EKeys::R)BeginRound(Demo);
        else return false;
        return true;
    }
    if(View==EView::Result)
    {
        if(Key==EKeys::Enter || Key==EKeys::R)BeginRound(Demo);
        else if(Key==EKeys::Escape)Dispatch(ECmd::Back);
        else return false;
        return true;
    }
    if(Key==EKeys::Escape)Dispatch(ECmd::Library);
    else if(Key==EKeys::SpaceBar)Dispatch(ECmd::Listen);
    else if(Key==EKeys::Home)Dispatch(ECmd::Home);
    else if(Key==EKeys::Enter)Dispatch(ECmd::Start);
    else if(Key==EKeys::MouseScrollUp || Key==EKeys::PageUp)Dispatch(ECmd::Rewind);
    else if(Key==EKeys::MouseScrollDown || Key==EKeys::PageDown)Dispatch(ECmd::Forward);
    else if(Key==EKeys::Delete || Key==EKeys::BackSpace)Dispatch(ECmd::Remove);
    else if(Key==EKeys::A)Dispatch(ECmd::Accent);
    else if(Key==EKeys::Equals || Key==EKeys::Add)Dispatch(ECmd::FretUp);
    else if(Key==EKeys::Hyphen || Key==EKeys::Subtract)Dispatch(ECmd::FretDown);
    else if(Key==EKeys::S && Control)Dispatch(ECmd::Save);
    else if(Key==EKeys::Z && Control)History(Shift);
    else if(Key==EKeys::Y && Control)History(true);
    else if(Key==EKeys::Left || Key==EKeys::Right || Key==EKeys::Up || Key==EKeys::Down)
    {
        const int Dir=Key==EKeys::Left || Key==EKeys::Up?-1:1;
        if(Selected>=0)
        {
            Record();
            auto& N=Song->Map.notes[Selected];
            if(Key==EKeys::Up || Key==EKeys::Down)N.place(FMath::Clamp(N.lane+Dir,0,5),N.fret);
            else N.time=FMath::Clamp(N.time+Dir*(Shift?.001:.010),0.,Song->Clip.length()-.001);
            SortSelected();
        }
        else Seek(Position+Dir*(Shift?.001:.05));
    }
    else return false;
    return true;
}

// Изолированная проверка двумя запусками штатной игры.
void APulseScreen::CheckWorkflow()
{
    const double Now=FPlatformTime::Seconds();
    auto Finish=[&](bool Ok)
    {
        const FString Result=FString::Printf(TEXT("PULSE_CHECK phase=%s step=%d result=%s"),*TestCase,TestStep,Ok?TEXT("PASS"):TEXT("FAIL"));
        UE_LOG(LogTemp,Display,TEXT("%s"),*Result);
        FFileHelper::SaveStringToFile(Result,*(TestFolder/(TestCase+TEXT(".txt"))));
        TestCase.Empty();
        FPlatformMisc::RequestExit(false);
    };
    if(Pending.IsValid())return;
    auto Snap=[&](const FString& File){FScreenshotRequest::RequestScreenshot(TestFolder/(File+TEXT(".png")),false,false);};
    auto Point=[&](double X,double Y){Mouse=FVector2D(X,Y);Click(false);};
    auto Press=[&](FKey Key){OnInput(Key,IE_Pressed);OnInput(Key,IE_Released);};
    auto Tap=[&](double X,double Y){Point(X,Y);Release();};
    auto Next=[&](double Delay){TestStep++;TestAt=Now+Delay;};
    if(!Ridge){Finish(false);return;}
    if(TestCase==TEXT("edit"))
    {
        switch(TestStep)
        {
        case 0:
            if(TestFile.IsEmpty() || Titles.Num()){Finish(false);return;}
            Snap(TEXT("01-library"));Next(.5);return;
        case 1:Tap(1225,45);Next(.5);return;
        case 2:
            if(View!=EView::Tuner || Pickup.running()){Finish(false);return;}
            Tap(600,736);Next(.48);return;
        case 3:
            if(!DemoTune || !Detector.pitch().valid() || Detector.pitch().midi!=40){Finish(false);return;}
            Snap(TEXT("02-tuner"));Next(8.9);return;
        case 4:
            if(TestNotes!=6 || Pickup.running()){Finish(false);return;}
            Press(EKeys::Escape);Next(.4);return;
        case 5:
            Tap(991,45);Next(.25);return;
        case 6:
            if(View!=EView::Hear || Song || Pickup.running()){Finish(false);return;}
            Press(EKeys::SpaceBar);Next(.9);return;
        case 7:
            if(!DemoTune || HeardChord.name()!="Em" || Pickup.running()){Finish(false);return;}
            Press(EKeys::SpaceBar);Press(EKeys::Escape);Next(.3);return;
        case 8:
        {
            if(View!=EView::Library || HeardChord.count || DemoTune || Guide.running()){Finish(false);return;}
            // Отдельная запись с известными нотами проверяет импорт и переход со старой схемы.
            const FString Probe=TestFolder/TEXT("Probe");
            if(FPaths::FileExists(Probe/TEXT("chart.json")))
            {
                auto Plain=FPulseSong::Load(Probe/TEXT("recording.wav"),false);
                auto Legacy=FPulseSong::Load(Probe,true);
                const int Expected[]={40,43,45,48,50,53,55,57,59,62,64,67,71,76,83,88};
                for(const auto& Check:{Plain,Legacy})
                {
                    if(!Check->Error.IsEmpty() || Check->Map.notes.size()!=16){Finish(false);return;}
                    for(int I=0;I<16;++I)
                    {
                        const auto& N=Check->Map.notes[I];
                        if(N.midi!=Expected[I] || N.suggested || N.midi!=Guitar::open[N.lane]+N.fret)
                        {
                            UE_LOG(LogTemp,Error,TEXT("GUITAR_IMPORT i=%d expected=%d got=%d"),I,Expected[I],N.midi);
                            Finish(false);return;
                        }
                    }
                }
                if(!Legacy->Legacy || !Legacy->Folder.IsEmpty() || !Legacy->Draft){Finish(false);return;}
                UE_LOG(LogTemp,Display,TEXT("GUITAR_IMPORT detected=16 legacy=16"));
            }
            const FString Multi=TestFolder/TEXT("Probe/chords.wav");
            if(FPaths::FileExists(Multi))
            {
                const auto Imported=FPulseSong::Load(Multi,false);
                if(!Imported->Error.IsEmpty()){Finish(false);return;}
                const auto& Data=Imported->Map;
                const char* Names[]={"Em","G","C","D","Am","Dm","E","A7"};
                const int Expected[][6]={{40,47,52,55,59,64},{43,47,50,55,59,67},{48,52,55,60,64},{50,57,62,66},
                    {45,52,57,60,64},{50,57,62,65},{40,47,52,56,59,64},{45,52,55,61,64}};
                int Found=0;
                for(size_t J=0;J<Data.notes.size();)
                {
                    const auto Group=PulseRhythm::group(Data,J);
                    UE_LOG(LogTemp,Display,TEXT("CHORD_IMPORT t=%.3f chord=%s notes=%s"),Data.notes[J].time,*ChordName(Group),*ToneList(Group));
                    if(Found>=8 || Group.name()!=Names[Found] || std::abs(Data.notes[J].time-.27-Found)>.02){Finish(false);return;}
                    for(const int Key:Expected[Found])if(Key && !Group.contains(Key)){Finish(false);return;}
                    ++Found;J=PulseRhythm::endGroup(Data,J);
                }
                if(Found!=8 || Data.notes.size()!=41){Finish(false);return;}
                // Подаём отсчёты исходного WAV через потоковый анализатор.
                // Сравнение с картой происходит после распознавания всех ударов.
                const auto& Raw=Imported->Clip;
                Guitar::Band Input;Input.reset(Raw.rate);
                std::vector<Guitar::Strum> StrumsInFile;
                for(int At=0;At<Raw.frames();At+=441)
                    Input.process(Raw.pcm.data()+At*Raw.channels,FMath::Min(441,Raw.frames()-At),Raw.channels,0,StrumsInFile);
                PulseRhythm::Run Score;Score.reset(Data.notes.size());
                if(StrumsInFile.size()!=8){Finish(false);return;}
                for(const auto& Hit:StrumsInFile)
                {
                    const auto Match=Score.strum(Data,Hit.when,Hit.chord);
                    if(!Match.complete() || Match.grade!=2){Finish(false);return;}
                }
                if(Score.hits!=41 || Score.extra){Finish(false);return;}
                UE_LOG(LogTemp,Display,TEXT("CHORD_STREAM chords=%d notes=%d perfect=%d extra=%d"),
                    int(StrumsInFile.size()),Score.hits,Score.perfect,Score.extra);
                Imported->Title=TEXT("Аккорды · проба");
                if(!Imported->Save(TestFolder/TEXT("ChordCards"))){Finish(false);return;}
                const auto Reopened=FPulseSong::Load(Imported->Folder,true);
                if(!Reopened->Error.IsEmpty() || Reopened->Map.notes.size()!=Data.notes.size()){Finish(false);return;}
                for(size_t J=0;J<Data.notes.size();++J)
                {
                    const auto& A=Data.notes[J];const auto& B=Reopened->Map.notes[J];
                    if(A.lane!=B.lane || A.fret!=B.fret || A.midi!=B.midi || std::abs(A.time-B.time)>.0001){Finish(false);return;}
                }
            }
            Load(TestFile,false);Next(.6);return;
        }
        case 9:
        {
            if(!Song || !Song->Draft || View!=EView::Editor || std::abs(Song->Map.bpm-120)>.2 ||
               std::abs(Song->Map.first-.24)>.015 || Song->Map.notes.size()!=48){Finish(false);return;}
            Snap(TEXT("03-draft"));Next(.6);return;
        }
        case 10:
        {
            Press(EKeys::Escape);
            if(ConfirmAction!=ECmd::Library){Finish(false);return;}
            Press(EKeys::Escape);
            if(View!=EView::Editor || ConfirmAction!=ECmd::None){Finish(false);return;}
            const auto Initial=Song->Map.notes.size();
            Tap(128+1416*1.49/8,404);
            if(Selected<0 || Song->Map.notes.size()!=Initial+1){Finish(false);return;}
            Press(EKeys::Right);
            if(std::abs(Song->Map.notes[Selected].time-1.50)>.015){Finish(false);return;}
            Press(EKeys::Delete);
            if(Selected!=-1 || Song->Map.notes.size()!=Initial){Finish(false);return;}
            const auto Upper=Song->Map.notes[0];
            Tap(128+1416*Upper.time/8,392+48*Upper.lane);Press(EKeys::Delete);
            const auto N=Song->Map.notes[0];
            Point(128+1416*N.time/8,392+48*N.lane);
            Mouse=FVector2D(128+1416*.49/8,632);Drag();Release();
            if(Selected!=0){Finish(false);return;}
            Next(.1);return;
        }
        case 11:
        {
            for(int I=0;I<24 && Song->Map.notes[0].fret>0;++I)Tap(388,830);
            Tap(550,830);Tap(550,830);Tap(550,830);
            Press(EKeys::A);
            Tap(1223,170); // Сдвиг сетки на 10 мс.
            Tap(906,725);
            if(std::abs(Song->Map.first-.24)>.005){Finish(false);return;}
            Tap(1030,725);
            if(Song->Map.notes[0].lane!=5 || Song->Map.notes[0].fret!=3 || Song->Map.notes[0].midi!=43 || std::abs(Song->Map.notes[0].time-.49)>.015 ||
               Song->Map.notes[0].accent || std::abs(Song->Map.first-.25)>.015 || Song->Draft)
            {Finish(false);return;}
            // Собираем соль мажор вручную на трёх басовых струнах.
            OnInput(EKeys::LeftControl,IE_Pressed);
            Tap(221,584);Press(EKeys::Add);Press(EKeys::Add);
            Tap(221,536);
            const auto Added=PulseRhythm::group(Song->Map,0);
            Press(EKeys::Z);
            if(PulseRhythm::group(Song->Map,0).count!=2){Finish(false);return;}
            Press(EKeys::Y);OnInput(EKeys::LeftControl,IE_Released);
            if(Added.name()!="G" || !Added.same(PulseRhythm::group(Song->Map,0)) || Song->Map.notes.size()!=49)
            {Finish(false);return;}
            Tap(724,320);Tap(1270,44);
            if(Dirty || Song->Folder.IsEmpty()){Finish(false);return;}
            Press(EKeys::Home);Press(EKeys::SpaceBar);
            Next(.75);return;
        }
        case 12:
            if(!Player.running() || Position<.2){Finish(false);return;}
            Press(EKeys::SpaceBar);Tap(1270,44);
            Next(4.6);return;
        case 13:Snap(TEXT("04-editor"));Next(.5);return;
        default:Finish(!Dirty && !Song->Folder.IsEmpty());return;
        }
    }
    if(TestCase!=TEXT("play")){Finish(false);return;}
    switch(TestStep)
    {
    case 0:
        if(Titles.Num()!=1){Finish(false);return;}
        Snap(TEXT("05-library"));Next(.5);return;
    case 1:Tap(200,302);Next(.5);return;
    case 2:
        if(!Song || Dirty || Song->Draft || Song->Map.notes.size()!=49 || PulseRhythm::group(Song->Map,0).name()!="G" ||
            Song->Map.notes[2].lane!=5 || Song->Map.notes[2].fret!=3 || Song->Map.notes[2].midi!=43 ||
            std::abs(Song->Map.notes[2].time-.49)>.015 || Song->Map.notes[2].accent ||
            std::abs(Song->Map.first-.25)>.015){Finish(false);return;}
        Tap(768,44);Next(0);return;
    case 3:
        if(View!=EView::Stage){Finish(false);return;}
        if(!Demo || Pickup.running()){Finish(false);return;}
        if(Position<-.35 && TestNotes==0)
        {
            // Отдельные пробы обратной связи завершаются до старта партии.
            const auto Right=Guitar::Reading{Guitar::hz(43),1.,.1,43,0};
            const auto Wrong=Guitar::Reading{Guitar::hz(44),1.,.1,44,0};
            Guitar::Chord Attempt;Attempt.add(Right);
            JudgeStrum(Attempt,.25);
            if(Feedback!=TEXT("МИМО РИТМА")){Finish(false);return;}
            Attempt.add(Wrong);JudgeStrum(Attempt,.49);
            if(Feedback!=TEXT("ЛИШНЯЯ  G#2") || Round.hits!=1 || MissingRows!=24){Finish(false);return;}
            Round.reset(Song->Map.notes.size());Feedback.Empty();LastRow=-1;
            LitRows=MissingRows=0;FlashUntil=FeedbackUntil=0;
            TestNotes=1;
        }
        if(Position>1.0){Press(EKeys::SpaceBar);Next(.4);}
        return;
    case 4:
        if(!Paused || !Round.hits || TestNotes!=1){Finish(false);return;}
        Press(EKeys::SpaceBar);Next(0);return;
    case 5:
        if(View==EView::Result)
        {
            if(Round.hits!=49 || Round.extra!=0 || Round.score<=0 || FullChords!=24){Finish(false);return;}
            Next(.4);return;
        }
        if(View!=EView::Stage){Finish(false);return;}
        if(!TestHit && Position>=5.35){Snap(TEXT("06-stage"));TestHit=true;}
        return;
    case 6:Snap(TEXT("07-results"));Next(.5);return;
    case 7:Press(EKeys::Escape);Next(.4);return;
    case 8:
        if(View!=EView::Editor){Finish(false);return;}
        Press(EKeys::Escape);Next(.4);return;
    case 9:
        if(View!=EView::Library){Finish(false);return;}
        Tap(1200,556);Next(0);return;
    case 10:
        if(View!=EView::Stage || !Song->Exercise || !Demo || Pickup.running()){Finish(false);return;}
        if(Position>3.22)
        {
            if(Round.hits<4 || Poly.chord().count!=1){Finish(false);return;}
            Snap(TEXT("08-exercise"));Next(.6);
        }
        return;
    case 11:
        if(View==EView::Result)
        {
            if(Round.hits!=24 || Round.extra!=0 || Round.misses!=0){Finish(false);return;}
            Next(.4);return;
        }
        if(View!=EView::Stage){Finish(false);return;}
        return;
    case 12:
        Press(EKeys::Escape);Next(.5);return;
    case 13:
        if(View!=EView::Library){Finish(false);return;}
        Tap(1210,351);TestHit=false;Next(0);return;
    case 14:
        if(View==EView::Result)
        {
            if(FullChords!=12 || TotalChords!=12 || Round.misses || Round.extra)
            {Finish(false);return;}
            Next(.3);return;
        }
        if(View!=EView::Stage || !Demo || Pickup.running()){Finish(false);return;}
        if(Position>.90 && !TestHit){Snap(TEXT("09-chords"));TestHit=true;}
        return;
    case 15:Snap(TEXT("10-chord-result"));Next(.4);return;
    case 16:
        Press(EKeys::Escape);
        if(View!=EView::Library || Pickup.running() || Player.running()){Finish(false);return;}
        Library=TestFolder/TEXT("ChordCards");Scan();Next(.35);return;
    case 17:
        if(Titles.Num()!=1){Finish(false);return;}
        Tap(200,302);Next(.4);return;
    case 18:
        if(!Song || !Song->Draft || View!=EView::Editor || Song->Map.notes.size()!=41){Finish(false);return;}
        Tap(128+1416*.27/8,536);Next(.2);return;
    case 19:
        if(Selected<0){Finish(false);return;}
        Snap(TEXT("11-chord-editor"));Next(.4);return;
    case 20:Tap(768,44);Next(0);return;
    case 21:
        if(View==EView::Result)
        {
            if(FullChords!=8 || TotalChords!=8 || Round.hits!=41 || Round.extra || Round.misses ||
                Pickup.running() || Player.running()){Finish(false);return;}
            Press(EKeys::Escape);Press(EKeys::T);Next(.3);return;
        }
        if(View!=EView::Stage || !Demo || Pickup.running()){Finish(false);return;}
        return;
    case 22:
        if(View!=EView::Tuner || Pickup.running()){Finish(false);return;}
        Tap(1170,45);Next(.4);return;
    case 23:
        if(View!=EView::Hear || Pickup.running()){Finish(false);return;}
        Tap(1250,825);Next(.87);return;
    case 24:
    {
        const std::array<int,6> Expected={0,0,0,2,2,0};
        if(!DemoTune || Pickup.running() || HeardChord.name()!="Em" || HeardChord.fingering()!=Expected)
        {Finish(false);return;}
        Snap(TEXT("12-heard"));Next(2.6);return;
    }
    case 25:
        if(HeardChord.name()!="C" || HeardChord.count!=5){Finish(false);return;}
        Snap(TEXT("13-heard-C"));Next(.5);return;
    case 26:
        if(DemoTune)return;
        if(HeardChord.name()!="Em" || HeardChord.count!=6 || Guide.running()){Finish(false);return;}
        Press(EKeys::Escape);
        Finish(View==EView::Editor && !Pickup.running() && !HeardChord.count && !Player.running());return;
    default:Finish(false);return;
    }
}
