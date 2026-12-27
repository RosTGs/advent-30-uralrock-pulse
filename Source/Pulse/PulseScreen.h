#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "Async/Future.h"
#include "SongFile.h"
#include "Engine/Font.h"
#include "PulseScreen.generated.h"

UCLASS()
class APulseMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    APulseMode();
};

UCLASS()
class APulseController : public APlayerController
{
    GENERATED_BODY()
public:
    virtual void BeginPlay() override;
    virtual bool InputKey(const FInputKeyEventArgs& Event) override;
};

enum class EPulseView : uint8 { Library, Editor, Stage, Result, Tuner, Hear };
enum class EPulseCmd : uint8
{
    None,Import,Open,Library,Back,Save,Start,FirstMinus,FirstPlus,BpmMinus,BpmPlus,
    Tune,Hear,TuneBack,Source,Connect,InputChannel,ListenTone,TuneTarget,TuneDemo,Demonstrate,Exercise,ShowExercise,ChordExercise,ChordShow,
    FretDown,FretUp,DelayDown,DelayUp,Grid,Listen,Home,ZoomIn,ZoomOut,Undo,Redo,Mark,Pause,Resume,
    Rewind,Forward,Discard,Cancel,Confirm,Down,Up,Accent,Remove
};
struct FPulseHit
{
    FBox2D Rect;
    EPulseCmd Action;
    int32 Index;
};
struct FPulseEdit
{
    PulseRhythm::Chart Chart;
    bool Draft=true;
    int32 Selected=-1;
};

UCLASS()
class APulseScreen : public AHUD
{
    GENERATED_BODY()
public:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void DrawHUD() override;
    virtual void Tick(float DeltaSeconds) override;
    bool OnInput(FKey Key, EInputEvent Event);

private:
    UPROPERTY() TObjectPtr<UTexture2D> Ridge;
    UPROPERTY() TObjectPtr<UFont> Type;
    TSharedPtr<FPulseSong> Song;
    TFuture<TSharedPtr<FPulseSong>> Pending;
    LocalAudio::Player Player,Guide;
    LocalAudio::Input Pickup;
    LocalAudio::Clip GuideClip;
    Guitar::Tracker Detector;
    Guitar::Band Poly;
    Guitar::Chord HeardChord;
    std::vector<Guitar::Strum> Strums;
    int32 LitRows=0,MissingRows=0,FullChords=0,TotalChords=0;
    FString LastSound;
    TArray<FString> Sources;
    EPulseView Previous=EPulseView::Library;
    int32 Device=-1,Channel=0,Target=-1,Delay=0,GenIndex=0,LastRow=-1;
    double FlashUntil=0,LastInput=0;
    bool Demo=false,DemoTune=false;
    FString SignalError;
    std::vector<int16_t> Chunks,DemoSamples;
    std::vector<Guitar::Pick> Played;
    void OpenTuner();
    void CloseTuner();
    void StopSignal();
    bool StartSignal();
    void ReadSignal(double Now);
    void Example(int Row);
    void MakeGuide(const FPulseSong& Piece);
    void ChordExample();
    void DrawHear();
    void Judge(const Guitar::Pick& Pick,double Time);
    void DrawTuner();
    void JudgeStrum(const Guitar::Chord& Chord,double Time);
    void DrawNeck(float Top,const std::array<int,6>& Current,const std::array<int,6>& Upcoming);
    static FString ChordName(const Guitar::Chord& Tone);
    static FString ToneList(const Guitar::Chord& Tone);
    static FString PitchName(int Midi);
    static FString PitchLetter(int Midi);
    PulseRhythm::Run Round;
    EPulseView View=EPulseView::Library;
    FString Library,Status,Feedback;
    TArray<FString> Folders,Titles;
    TArray<FPulseHit> Buttons;
    TArray<FPulseEdit> Past,Future;
    EPulseCmd ConfirmAction=EPulseCmd::None;
    int32 ConfirmIndex=0,Offset=0,Selected=-1;
    double Position=0,WindowStart=0,Span=8,CountStart=0,FeedbackUntil=0,StatusUntil=0;
    double PressOffset=0,LastRead=0,ReadAt=0,TrackEnd=-1;
    float Scale=1,Left=0,Top=0;
    FVector2D Mouse{-1,-1},PressPoint{-1,-1};
    bool Dirty=false,Paused=false,Dragging=false,Changed=false,Seeking=false,Shift=false,Control=false;
    FString TestCase,TestFolder,TestFile;
    int32 TestStep=0;
    double TestAt=0;
    bool TestHit=false;
    int32 TestNotes=0;

    void Scan();
    void Load(const FString& Path,bool bChart);
    void CompleteLoad();
    bool Save();
    void Message(const FString& Text);
    void Dispatch(EPulseCmd Cmd,int Index=0);
    void ReadMouse();
    void Click(bool Right);
    void Drag();
    void Release();
    void Seek(double NewTime);
    void MoveView(double Delta);
    void Record();
    void History(bool bRedo);
    void SortSelected();
    double Snapped(double Time) const;
    double AtMouse() const;
    int Lane() const;
    int Nearest() const;
    double NoteWidth() const;
    double WidthInTime() const;
    void BeginRound(bool bDemo);
    bool Sound();
    void CheckWorkflow();

    void Box(float X,float Y,float W,float H,uint32 Tint,float Alpha=1,float Radius=0);
    void Label(const FString& Value,float X,float Y,float Size,uint32 Tint=0xFFF1D8,
        const TCHAR* Face=TEXT("Bold"),float Anchor=0,float MaxWidth=0);
    void Button(EPulseCmd Action,const FString& Title,float X,float Y,float W,float H,
        uint32 Color=0x181F20,uint32 TextColor=0xFFF1D8,int Index=0,float Size=19);
    void Artwork(float X,float Y,float W,float H);
    void Brand();
    void DrawLibrary();
    void DrawEditor();
    void DrawStage();
    void DrawOutcome();
    void DrawConfirm();
};
