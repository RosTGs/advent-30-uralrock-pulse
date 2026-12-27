#include "PulseScreen.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"

namespace
{
constexpr uint32 Ink=0x101516, Paper=0xFFF1D8, Orange=0xFF582D, Mint=0x83EBC0;
constexpr uint32 Pane=0x181F20, Muted=0xABB4AC, Border=0x354040;
constexpr uint32 Keys[]={0x90D5FF,Mint,0xD6EB80,0xFFCC6D,0xFF965A,0xFF745F};
const TCHAR* const Letters[]={TEXT("1   E"),TEXT("2   B"),TEXT("3   G"),TEXT("4   D"),TEXT("5   A"),TEXT("6   E")};
constexpr auto Heavy=TEXT("Black");
constexpr auto Italic=TEXT("BlackItalic");
FLinearColor Shade(uint32 Value,float Alpha)
{
    auto C=FLinearColor::FromSRGBColor(FColor(uint8(Value>>16),uint8(Value>>8),uint8(Value)));
    C.A=Alpha;return C;
}
FString Stamp(double Seconds,bool Precise=false)
{
    const int Ms=FMath::Max(0,FMath::RoundToInt(Seconds*1000));
    FString S=FString::Printf(TEXT("%d:%02d"),Ms/60000,Ms/1000%60);
    return Precise?S+FString::Printf(TEXT(".%03d"),Ms%1000):S;
}
FString Tempo(double Bpm)
{
    int Places=std::abs(std::round(Bpm*10.)-Bpm*10.)>.0001?3:1;
    return FString::Printf(TEXT("%.*f"),Places,Bpm).Replace(TEXT("."),TEXT(","));
}
}
using Cmd=EPulseCmd;
using Screen=EPulseView;
void APulseScreen::Box(float X,float Y,float W,float H,uint32 Tint,float Alpha,float Radius)
{
    if(W<=0 || H<=0)return;
    const auto Color=Shade(Tint,Alpha);
    const float PX=Left+X*Scale,PY=Top+Y*Scale,PW=W*Scale,PH=H*Scale;
    const float R=FMath::Min3(Radius*Scale,PW*.5f,PH*.5f);
    if(R<1){DrawRect(Color,PX,PY,PW,PH);return;}
    const int Height=FMath::Max(1,FMath::FloorToInt(R));
    DrawRect(Color,PX,PY+Height,PW,PH-2*Height);
    for(int I=0;I<Height;I++)
    {
        float Inset=R-FMath::Sqrt(FMath::Max(0.f,R*R-FMath::Square(R-I-.5f)));
        DrawRect(Color,PX+Inset,PY+I,PW-2*Inset,1);
        DrawRect(Color,PX+Inset,PY+PH-I-1,PW-2*Inset,1);
    }
}
void APulseScreen::Label(const FString& Value,float X,float Y,float Size,uint32 Tint,const TCHAR* Face,float Anchor,float MaxWidth)
{
    FSlateFontInfo Font(Type.Get(),Size*.75f*Scale,FName(Face));
    const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    FString Display=Value;
    if(MaxWidth>0)
    {
        float W=Measure->Measure(Value,Font).X;
        if(W>MaxWidth*Scale)
        {
            Font.Size=FMath::Max(Font.Size*.72f,Font.Size*MaxWidth*Scale/W);
            if(Measure->Measure(Value,Font).X>MaxWidth*Scale)
            {
                int32 L=0,R=Value.Len();
                while(R>L)
                {
                    int32 I=(L+R+1)/2;
                    if(Measure->Measure(Value.Left(I)+TEXT("…"),Font).X>MaxWidth*Scale)R=I-1;
                    else L=I;
                }
                Display=Value.Left(L)+TEXT("…");
            }
        }
    }
    const auto Extent=Measure->Measure(Display,Font);
    FCanvasTextItem Item(FVector2D(Left+X*Scale-Anchor*Extent.X,Top+Y*Scale-Extent.Y*.5f),
        FText::FromString(Display),Font,Shade(Tint,1));
    Canvas->DrawItem(Item);
}
void APulseScreen::Button(EPulseCmd Action,const FString& Title,float X,float Y,float W,float H,
    uint32 Color,uint32 TextColor,int Index,float Size)
{
    const FBox2D Rect(FVector2D(X,Y),FVector2D(X+W,Y+H));
    Buttons.Add({Rect,Action,Index});
    Box(X,Y,W,H,Color,1,6);
    if(Rect.IsInside(Mouse))Box(X,Y,W,H,Color==Paper?Ink:Paper,.16f,6);
    Label(Title,X+W*.5f,Y+H*.5f,Size,TextColor,TEXT("Bold"),.5f,W-12);
}
void APulseScreen::Artwork(float X,float Y,float W,float H)
{
    if(!Ridge)return;
    const float Aspect=Ridge->GetSizeX()/float(Ridge->GetSizeY());
    const float U=FMath::Min(1.f,W/H/Aspect),V=FMath::Min(1.f,H*Aspect/W);
    DrawTexture(Ridge,Left+X*Scale,Top+Y*Scale,W*Scale,H*Scale,(1-U)*.5f,(1-V)*.5f,U,V);
}
void APulseScreen::Brand()
{
    Label(TEXT("URALROCK"),40,44,34,Paper,Italic);
    Label(TEXT("PULSE"),225,46,21,Orange,Italic);
}
void APulseScreen::DrawHUD()
{
    Super::DrawHUD();
    if(!Canvas || !Type)return;
    Buttons.Reset();
    Scale=FMath::Min(Canvas->SizeX/1600.f,Canvas->SizeY/900.f);
    if(Scale<=0)return;
    Left=(Canvas->SizeX-1600*Scale)*.5f;Top=(Canvas->SizeY-900*Scale)*.5f;
    DrawRect(Shade(Ink,1),0,0,Canvas->SizeX,Canvas->SizeY);
    ReadMouse();
    switch(View)
    {
    case Screen::Library:DrawLibrary();break;
    case Screen::Editor:DrawEditor();break;
    case Screen::Tuner:DrawTuner();break;
    case Screen::Hear:DrawHear();break;
    case Screen::Stage:DrawStage();break;
    case Screen::Result:DrawOutcome();break;
    }
    if(ConfirmAction!=Cmd::None)DrawConfirm();
    if(Pending.IsValid())
    {
        Box(0,0,1600,900,Ink,.85f);
        Label(TEXT("Подготовка трека"),800,408,52,Paper,Heavy,.5);
        Label(TEXT("Загрузка звука и разметка ритма на компьютере"),800,480,22,Muted,TEXT("Bold"),.5);
        Box(590,530,420,4,Border);
        Box(590+160*(1+FMath::Sin(float(FMath::Fmod(FPlatformTime::Seconds(),4.))*UE_PI)),530,100,4,Mint);
    }
    if(FPlatformTime::Seconds()<StatusUntil && !Status.IsEmpty())
    {
        Box(295,825,1010,60,Ink,1,8);
        Box(295,825,5,60,Mint);
        Label(Status,800,854,21,Paper,TEXT("Bold"),.5,975);
    }
}
void APulseScreen::DrawLibrary()
{
    Artwork(0,0,1600,900);
    Box(0,0,1600,900,Ink,.13f);
    Box(0,0,1600,88,Ink);
    Brand();
    Label(TEXT("Мои карты"),370,44,30,Paper,Heavy);
    Button(Cmd::Hear,TEXT("Свободная игра"),857,18,262,52,Pane,Mint,0,22);
    Button(Cmd::Tune,TEXT("Тюнер"),1140,18,170,52,Mint,Ink,0,22);
    if(Song)Button(Cmd::Back,TEXT("К редактору"),1330,18,230,52);
    if(Titles.IsEmpty())
    {
        Box(0,481,1600,419,Ink,.78f);
        Label(TEXT("ЭЛЕКТРОГИТАРА     /     СТАНДАРТНЫЙ СТРОЙ"),69,533,21,Mint,Heavy);
        Label(TEXT("ШЕСТЬ СТРУН"),62,603,96,Paper,Italic);
        Label(TEXT("Аккорды"),73,719,30,Paper,Heavy);
        Label(TEXT("Одиночные ноты"),73,802,26,Paper);
        Button(Cmd::ChordExercise,TEXT("Играть на гитаре"),347,685,270,66,Orange,Ink,0,23);
        Button(Cmd::ChordShow,TEXT("Показ аккордов"),631,685,277,66,Mint,Ink,0,23);
        Button(Cmd::Exercise,TEXT("Играть на гитаре"),347,770,270,64,Pane,Paper,0,22);
        Button(Cmd::ShowExercise,TEXT("Показ нот"),631,770,277,64,Border,Paper,0,22);
        Box(977,535,1,297,Border);
        Label(TEXT("СВОЯ МУЗЫКА"),1050,572,26,Paper,Heavy);
        Label(TEXT("Создайте табулатуру из записи"),1050,627,22,Paper);
        Button(Cmd::Import,TEXT("+    Свой трек"),1050,678,445,77,Paper,Ink,0,27);
        Label(TEXT("WAV    /    MP3    /    FLAC    /    M4A"),1050,810,19,Muted);
        return;
    }
    Box(74,146,852,677,Ink,.95f,12);
    Label(TEXT("Моя музыка"),116,214,44,Paper,Heavy);
    Label(FString::Printf(TEXT("%d – %d   /   %d"),Offset+1,FMath::Min(Offset+6,Titles.Num()),Titles.Num()),878,212,20,Muted,TEXT("Bold"),1);
    for(int I=0;I<6 && Titles.IsValidIndex(I+Offset);I++)
    {
        float Y=270+I*76;
        FBox2D R(FVector2D(112,Y),FVector2D(890,Y+66));
        Buttons.Add({R,Cmd::Open,Offset+I});
        Box(112,Y,778,66,R.IsInside(Mouse)?Border:Pane,1,6);
        Label(FString::Printf(TEXT("%02d"),Offset+I+1),136,Y+33,18,Muted);
        Label(Titles[Offset+I],205,Y+33,24,Paper,TEXT("Bold"),0,495);
        Label(TEXT("Открыть"),855,Y+33,18,Mint,TEXT("Bold"),1);
    }
    if(Titles.Num()>6)
    {
        Button(Cmd::Up,TEXT("Выше"),113,747,132,48);
        Button(Cmd::Down,TEXT("Ниже"),257,747,132,48);
    }
    Box(1036,147,483,666,Ink,.95f,12);
    Label(TEXT("Аккорды"),1072,202,34,Paper,Heavy);
    Button(Cmd::ChordExercise,TEXT("Играть на гитаре"),1072,243,415,60,Orange,Ink,0,22);
    Button(Cmd::ChordShow,TEXT("Показ аккордов"),1072,315,415,60,Mint,Ink,0,22);
    Label(TEXT("Одиночные ноты"),1072,411,26,Paper,Heavy);
    Button(Cmd::Exercise,TEXT("Играть на гитаре"),1072,449,415,64,Mint,Ink,0,23);
    Button(Cmd::ShowExercise,TEXT("Показ нот"),1072,527,415,64,Border,Paper,0,22);
    Button(Cmd::Import,TEXT("+   Свой трек"),1072,620,415,86,Orange,Ink,0,30);
    Label(TEXT("Новая карта из аудиофайла"),1279,750,22,Paper,TEXT("Bold"),.5);
}
void APulseScreen::DrawEditor()
{
    const auto& Map=Song->Map;
    Brand();Box(338,23,1,42,Border);
    Label(TEXT("Табулатура"),370,44,29);
    Button(Cmd::Tune,TEXT("Тюнер"),568,18,124,52,Pane,Mint);
    Button(Cmd::Demonstrate,TEXT("Показ"),704,18,148,52);
    Button(Cmd::Library,TEXT("Мои карты"),865,18,162,52);
    Button(Cmd::Import,TEXT("Свой трек"),1039,18,157,52);
    Button(Cmd::Save,Dirty?TEXT("Сохранить •"):TEXT("Сохранить"),1208,18,166,52);
    Button(Cmd::Start,TEXT("Играть"),1386,18,174,52,Orange,Ink,0,21);
    Box(40,88,1520,1,Border);Artwork(40,109,111,100);
    Label(Song->Title,179,136,39,Paper,Heavy,0,508);
    Label(Song->Draft?TEXT("ЧЕРНОВИК"):TEXT("СВОЯ КАРТА"),180,184,17,Mint,Heavy);
    Label(Stamp(Song->Clip.length())+FString::Printf(TEXT("    /    Нот  %d"),int(Map.notes.size())),323,184,17,Muted);
    auto Stepper=[&](const FString& S,const FString& Value,int X,Cmd Dec,Cmd Inc)
    {
        Label(S,X,124,16,Muted);
        Button(Dec,TEXT("−"),X,147,44,48,Pane,Paper,0,25);
        Label(Value,X+116,171,24,Paper,TEXT("Bold"),.5,136);
        Button(Inc,TEXT("+"),X+190,147,44,48,Pane,Paper,0,25);
    };
    Stepper(TEXT("ТЕМП · BPM"),Tempo(Map.bpm),727,Cmd::BpmMinus,Cmd::BpmPlus);
    Stepper(TEXT("ПЕРВЫЙ БИТ"),FString::Printf(TEXT("%d мс"),FMath::RoundToInt(Map.first*1000.)),1013,Cmd::FirstMinus,Cmd::FirstPlus);
    Label(TEXT("ПРИВЯЗКА"),1290,124,16,Muted);
    Button(Cmd::Grid,Song->Division?FString::Printf(TEXT("Сетка   1/%d"),Song->Division):TEXT("Свободно"),1290,147,270,48);
    const double Range=WidthInTime(),End=WindowStart+Range;
    auto XAt=[&](double T){return float(128+1416*(T-WindowStart)/Range);};
    Box(40,238,1520,438,Pane,1,8);
    const double Unit=Range>=64?16:Range>=32?8:Range>=16?2:Range>=8?1:Range>=4?.5:.25;
    for(double T=FMath::CeilToDouble(WindowStart/Unit)*Unit;T<End-.04*Range;T+=Unit)
        Label(Stamp(T,Unit<1),XAt(T),260,16,Muted);
    const auto& Envelope=Song->Peaks.envelope;
    const double Window=Range/354;
    for(int I=0;I<354;I++)
    {
        int Start=int((WindowStart+I*Window)*200);
        float Peak=0;
        for(int J=Start;J<=int((WindowStart+(I+1)*Window)*200) && J<int(Envelope.size());J++)
            Peak=FMath::Max(Peak,Envelope[J]);
        float H=FMath::Clamp(FMath::Sqrt(Peak)*78,2.f,78.f);
        Box(128+4*I,319-H/2,3,H,Orange,.96f);
    }
    const int Division=FMath::Max(Song->Division/4,1);
    const double Step=60./Map.bpm/Division;
    for(int I=FMath::CeilToInt((WindowStart-Map.first)/Step);;I++)
    {
        double T=Map.first+Step*I;
        if(T>=End)break;
        Box(XAt(T),368,1,288,Muted,I%(Division*4)==0?.6f:I%Division==0?.23f:.08f);
    }
    for(int I=0;I<6;I++)
    {
        Box(49,375+48*I,63,34,Keys[I],1,6);
        Label(Letters[I],80,392+48*I,18,Ink,Heavy,.5);
        Box(128,368+48*I,1416,1,Border);
        Box(128,392+48*I,1416,1+I*.21f,Keys[I],.25f);
    }
    Box(128,656,1416,1,Border);
    // Вертикальная линия соединяет струны общего удара.
    if(!Dragging)
    for(size_t I=0;I<Map.notes.size();)
    {
        const auto Last=PulseRhythm::endGroup(Map,I);
        const auto& N=Map.notes[I];
        if(Last>I+1 && N.time>=WindowStart && N.time<=End)
        {
            const float X=FMath::Clamp(XAt(N.time),144.f,1528.f);
            const float Start=392+48*N.lane;
            Box(X-2,Start,4,48*(Map.notes[Last-1].lane-N.lane),Paper,.4f);
            if(Range<=16)
            {
                const FString Title=ChordName(PulseRhythm::group(Map,I));
                Box(X-28,277,56,26,Ink,.96f,4);
                Label(Title,X,290,17,Mint,Heavy,.5,53);
            }
        }
        I=Last;
    }
    const float W=float(NoteWidth());
    for(int I=0;I<int(Map.notes.size());I++)
    {
        const auto& N=Map.notes[I];
        if(N.time<WindowStart || N.time>End)continue;
        float X=FMath::Clamp(XAt(N.time)-W/2,128.f,1544-W);
        const float Y=379+N.lane*48;
        if(Selected==I)
        {
            Box(X-4,Y-4,W+8,32,Paper,1,7);Box(X-2,Y-2,W+4,28,Ink,1,6);
        }
        Box(X,Y,W,26,Keys[N.lane],1,4);
        const FString Value=FString::FromInt(N.fret)+(N.suggested?TEXT("?"):TEXT(""));
        if(W>15)Label(Value,X+W*.5f,Y+13,19,Ink,Heavy,.5f,W-3);
        if(N.accent)Box(X+W*.2f,Y-5,W*.60f,3,Paper);
    }
    if(Position>=WindowStart && Position<=End)
    {
        Box(XAt(Position),238,2,422,Paper);Box(XAt(Position)-4,238,10,6,Paper);
    }
    Box(128,664,1416,5,Border);
    Box(128+1416*WindowStart/Song->Clip.length(),664,1416*Range/Song->Clip.length(),5,Mint);
    Button(Cmd::Home,TEXT("В начало"),40,698,124,56);
    Button(Cmd::Listen,Player.running()?TEXT("Пауза"):TEXT("Слушать"),176,698,156,56,Paper,Ink);
    Label(Stamp(Position,true)+TEXT("   /   ")+Stamp(Song->Clip.length()),360,726,23);
    Button(Cmd::Rewind,TEXT("‹"),666,698,57,56,Pane,Paper,0,30);
    Button(Cmd::Forward,TEXT("›"),735,698,57,56,Pane,Paper,0,30);
    Button(Cmd::Undo,TEXT("Отменить"),818,698,144,56,Pane,Past.IsEmpty()?Muted:Paper);
    Button(Cmd::Redo,TEXT("Вернуть"),974,698,135,56,Pane,Future.IsEmpty()?Muted:Paper);
    Button(Cmd::ZoomOut,TEXT("−"),1138,698,52,56,Pane,Paper,0,25);
    Label(FString::Printf(TEXT("%.0f с"),Range),1236,726,21,Paper,TEXT("Bold"),.5);
    Button(Cmd::ZoomIn,TEXT("+"),1282,698,52,56,Pane,Paper,0,25);
    Button(Cmd::Mark,TEXT("Первый бит здесь"),1366,698,194,56);
    Box(40,788,1520,1,Border);
    if(Selected>=0)
    {
        const auto& N=Map.notes[Selected];
        Label(FString::Printf(TEXT("%d-я струна   ·   %s   ·   %s"),N.lane+1,*PitchLetter(N.midi),*Stamp(N.time,true)),40,830,21,Keys[N.lane]);
        Button(Cmd::FretDown,TEXT("−"),363,805,50,50,Border);
        Label(FString::Printf(TEXT("Лад  %d"),N.fret),470,830,22,Paper,Heavy,.5);
        Button(Cmd::FretUp,TEXT("+"),525,805,50,50,Border);
        Button(Cmd::Accent,N.accent?TEXT("Снять акцент"):TEXT("Акцент"),604,805,165,50);
        Button(Cmd::Remove,TEXT("Удалить"),779,805,126,50);
        Label(TEXT("Стрелки   ±10 мс  /  струна"),937,830,17,Muted);
    }
    else
    {
        Label(TEXT("Щелчок   добавить       ±   лад       ПКМ   удалить       A   акцент       Пробел   слушать"),40,822,19,Muted);
        Label(TEXT("Волна   выбрать время       Колесо   листать       Shift   точная правка       0   открытая струна"),40,859,17,Muted,TEXT("Regular"));
    }
    const auto SelectedGroup=Selected>=0 && !Dragging?PulseRhythm::group(Map,PulseRhythm::startGroup(Map,Selected)):Guitar::Chord{};
    const FString GroupTitle=SelectedGroup.count>1?FString::Printf(TEXT("Аккорд   %s"),*ChordName(SelectedGroup)):
        Song->Draft?TEXT("Черновая табулатура"):TEXT("Ручная правка");
    Label(GroupTitle,1560,823,19,Mint,TEXT("Bold"),1,284);
    Label(Selected>=0?TEXT("Ctrl + щелчок   добавить струну"):TEXT("?   проверьте высоту ноты"),1560,859,17,Muted,TEXT("Regular"),1);
}

FString APulseScreen::PitchLetter(int Midi)
{
    static const TCHAR* Names[]={TEXT("C"),TEXT("C#"),TEXT("D"),TEXT("D#"),TEXT("E"),TEXT("F"),TEXT("F#"),TEXT("G"),TEXT("G#"),TEXT("A"),TEXT("A#"),TEXT("B")};
    return Midi<0?TEXT("—"):FString::Printf(TEXT("%s%d"),Names[Midi%12],Midi/12-1);
}
FString APulseScreen::PitchName(int Midi)
{
    static const TCHAR* Names[]={TEXT("До"),TEXT("До-диез"),TEXT("Ре"),TEXT("Ре-диез"),TEXT("Ми"),TEXT("Фа"),TEXT("Фа-диез"),TEXT("Соль"),TEXT("Соль-диез"),TEXT("Ля"),TEXT("Ля-диез"),TEXT("Си")};
    return Midi<0?TEXT("—"):Names[Midi%12];
}
FString APulseScreen::ToneList(const Guitar::Chord& Tone)
{
    FString Value;
    for(int I=0;I<Tone.count;++I)
    {
        if(I)Value+=TEXT("  ");
        Value+=PitchLetter(Tone.tones[I].midi);
    }
    return Value;
}
FString APulseScreen::ChordName(const Guitar::Chord& Tone)
{
    const auto Name=Tone.name();
    return Name.empty()?ToneList(Tone):FString(UTF8_TO_TCHAR(Name.c_str()));
}
void APulseScreen::DrawNeck(float Y,const std::array<int,6>& Current,const std::array<int,6>& Upcoming)
{
    // Ширина ладов уменьшается к корпусу. Резервируем место для двух цифр.
    auto X=[](int N){return 173.f+1381.f*(1.f-FMath::Pow(.965f,float(N)))/(1.f-FMath::Pow(.965f,24.f));};
    auto Middle=[&](int N){return N?(X(N-1)+X(N))*.5f:141.f;};
    Box(38,Y-6,1524,224,Ink,1,9);
    Box(106,Y,1448,212,0x231C1B,1,5);
    Box(106,Y,67,212,Border);
    for(int I=0;I<=24;++I)
    {
        const float Place=Middle(I);
        const bool DoubleDot=I==12 || I==24;
        const bool Single=I%12==3 || I%12==5 || I%12==7 || I%12==9;
        if(DoubleDot || Single)
        {
            Box(Place-6,Y+(DoubleDot?65:100),12,12,Paper,.32f,6);
            if(DoubleDot)Box(Place-6,Y+135,12,12,Paper,.32f,6);
        }
        Box(X(I)-2,Y,I==0?6:3,212,Paper,I==0?.86f:.39f);
        const bool Focus=std::find(Current.begin(),Current.end(),I)!=Current.end();
        Label(FString::FromInt(I),Place,Y+239,Focus?24:18,Focus?Mint:Single||DoubleDot?Paper:Muted,Heavy,.5);
    }
    for(int R=0;R<6;++R)
    {
        const float CY=Y+18+35*R;
        const float Thick=1.6f+R*.55f;
        Label(Letters[R],72,CY,17,Keys[R],Heavy,.5);
        Box(107,CY-Thick*.5f,1447,Thick,Keys[R],Current[R]>=0?.94f:.49f);
        Box(107,CY+Thick*.5f,1447,1,Ink,.85f);
    }
    auto Marker=[&](int R,int F,bool Active)
    {
        if(R<0 || R>5 || F<0 || F>24)return;
        const float CX=Middle(F),CY=Y+18+35*R;
        Box(CX-19,CY-19,38,38,Ink,1,19);
        Box(CX-17,CY-17,34,34,Keys[R],Active?1.f:.7f,17);
        if(!Active)Box(CX-14,CY-14,28,28,Ink,1,14);
        Label(FString::FromInt(F),CX,CY,Active?21:17,Active?Ink:Keys[R],Heavy,.5);
    };
    for(int R=0;R<6;++R)
    {
        if(Upcoming[R]!=Current[R])Marker(R,Upcoming[R],false);
        if(Current[R]>=0)Marker(R,Current[R],true);
        else if(std::count(Current.begin(),Current.end(),-1)<5)
            Label(TEXT("×"),Upcoming[R]==0?103.f:141.f,Y+18+35*R,23,Muted,Heavy,.5);
    }
}
void APulseScreen::DrawStage()
{
    const double Now=FPlatformTime::Seconds();
    Artwork(0,0,1600,900);
    Box(0,0,1600,900,Ink,.32f);
    Box(0,0,1600,88,Ink);
    Brand();
    Label(Song->Title,358,44,26,Paper,Heavy,0,378);
    Label(Demo?TEXT("ПОКАЗ"):TEXT("ГИТАРА"),797,44,18,Mint,Heavy,.5);
    Box(875,42,270,5,Border);
    Box(875,42,270*FMath::Clamp(Position/Song->Clip.length(),0.,1.),5,Mint);
    Label(Stamp(Position)+TEXT("  /  ")+Stamp(Song->Clip.length()),1178,44,20,Paper,TEXT("Bold"),0,165);
    Button(Cmd::Pause,TEXT("Пауза"),1380,18,176,52);
    const auto& Map=Song->Map;
    const auto& Notes=Map.notes;
    size_t Next=Round.cursor;
    while(Next<Notes.size())
    {
        const auto Stop=PulseRhythm::endGroup(Map,Next);
        bool PendingNote=false;
        for(size_t J=Next;J<Stop;++J)if(!Round.grade[J])PendingNote=true;
        if(PendingNote && Notes[Next].time>=Position-.145)break;
        Next=Stop;
    }
    const size_t After=PulseRhythm::endGroup(Map,Next);
    const auto* N=Next<Notes.size()?&Notes[Next]:nullptr;
    const auto Shape=[&](size_t First)
    {
        std::array<int,6> Frets;Frets.fill(-1);
        const auto End=PulseRhythm::endGroup(Map,First);
        for(size_t J=First;J<End;++J)Frets[Notes[J].lane]=Notes[J].fret;
        return Frets;
    };
    const auto Current=Shape(Next),Upcoming=Shape(After);
    const auto TargetChord=PulseRhythm::group(Map,Next);
    Box(40,115,1520,105,Ink,.90f,12);
    if(N && After>Next+1)
    {
        Label(TEXT("ЦЕЛЬ"),69,144,16,Muted);
        Label(ChordName(TargetChord),69,185,39,Mint,Heavy,0,134);
        FString Positions;
        for(int R=5;R>=0;--R)
        {
            if(R<5)Positions+=TEXT("   ");
            Positions+=Current[R]<0?TEXT("×"):FString::FromInt(Current[R]);
        }
        Label(Positions,229,152,23,Paper,Heavy,0,290);
        Label(ToneList(TargetChord),229,189,17,Muted,TEXT("Bold"),0,291);
    }
    else if(N)
    {
        Label(TEXT("СЕЙЧАС"),69,144,16,Muted);
        Label(PitchLetter(N->midi),69,185,39,Keys[N->lane],Heavy);
        const FString Where=N->fret?FString::Printf(TEXT("Лад %d"),N->fret):TEXT("Открытая");
        Label(FString::Printf(TEXT("%d-я струна    /    %s"),N->lane+1,*Where),186,170,26,Paper,Heavy,0,337);
    }
    if(Position<0)Label(FString::Printf(TEXT("Старт через %d"),FMath::CeilToInt(-Position)),705,172,29,Paper,Heavy,.5);
    else if(Now<FeedbackUntil)Label(Feedback,695,169,30,Feedback==TEXT("ТОЧНО")?Mint:Paper,Italic,.5,305);
    else if(Poly.chord().count)Label(ChordName(Poly.chord()),690,169,33,Mint,Heavy,.5,300);
    auto Stat=[&](float X,const TCHAR* Caption,FString Value)
    {
        Label(Caption,X,147,15,Muted,Heavy,.5);Label(Value,X,184,30,Paper,Heavy,.5);
    };
    Stat(972,TEXT("СЕРИЯ"),FString::FromInt(Round.combo));
    Stat(1196,TEXT("СЧЁТ"),FString::FromInt(Round.score));
    Stat(1420,TEXT("ТОЧНОСТЬ"),FString::Printf(TEXT("%.0f %%"),Round.accuracy()));
    Box(40,244,1520,281,Ink,.955f,9);
    const double Step=60./Map.bpm;
    constexpr double Speed=392.;
    auto At=[&](double T){return float(321+(T-Position)*Speed);};
    for(int I=FMath::CeilToInt((Position-.47-Map.first)/Step);;I++)
    {
        const float X=At(Map.first+Step*I);
        if(X>1537)break;
        Box(X,251,1,267,Paper,I%4==0?.31f:.13f);
    }
    for(int R=0;R<6;++R)
    {
        const float Y=274+R*44;
        Label(Letters[R],81,Y,19,Keys[R],Heavy,.5);
        Box(126,Y,1410,1.3f+R*.42f,Keys[R],.43f);
        if((LitRows&(1<<R)) && Now<FlashUntil)Box(127,Y-19,1410,38,Keys[R],.13f);
        if((MissingRows&(1<<R)) && Now<FlashUntil)Box(45,Y-17,75,35,Orange,.36f,5);
    }
    Box(306,244,30,281,Paper,.08f);
    Box(319,244,4,281,Paper,.96f);
    Box(310,244,22,6,Paper);
    for(size_t I=Round.cursor;I<Notes.size();++I)
    {
        const auto& P=Notes[I];
        const float X=At(P.time);
        if(X>1518)break;
        if(Round.grade[I]!=0 || X<150)continue;
        float Y=274+44*P.lane;
        if((!I || Notes[I-1].time<P.time-.001) && I+1<Notes.size() && Notes[I+1].time-P.time<.001)
        {
            const auto Stop=PulseRhythm::endGroup(Map,I);
            const auto Group=PulseRhythm::group(Map,I);
            Box(X-2,Y,4,44*(Notes[Stop-1].lane-P.lane),Paper,.42f);
            Box(X-40,220,80,30,Ink,.98f,5);
            Label(ChordName(Group),X,235,20,I==Next?Mint:Paper,Heavy,.5,72);
        }
        if(I>=Next && I<After)Box(X-28,Y-21,56,42,Paper,1,9);
        Box(X-25,Y-18,50,36,Ink,1,8);
        Box(X-23,Y-16,46,32,Keys[P.lane],1,6);
        Label(FString::FromInt(P.fret),X,Y,22,Ink,Heavy,.5);
        if(P.accent)Box(X-13,Y-15,26,3,Ink);
    }
    Box(0,544,1600,356,Ink,.95f);
    Label(TEXT("ГРИФ"),43,571,19,Paper,Heavy);
    Label(TEXT("Цвет — цель     /     Контур — дальше     /     × — приглушить"),158,571,18,Muted);
    const auto& Signal=Now<FlashUntil && HeardChord.count?HeardChord:Poly.chord();
    FString Caption=Demo?TEXT("Синтетический сигнал"):TEXT("Сыграйте по табулатуре");
    if(Signal.count==1)Caption=FString::Printf(TEXT("Слышу   %s     %.1f Гц"),*PitchLetter(Signal.tones[0].midi),Signal.tones[0].frequency);
    if(Signal.count>1)
    {
        const auto Name=Signal.name();
        Caption=TEXT("Слышу   ");
        if(!Name.empty())Caption+=ChordName(Signal)+TEXT("    /    ");
        Caption+=ToneList(Signal);
    }
    Label(Caption,1552,571,20,Mint,Heavy,1,664);
    DrawNeck(607,Current,Upcoming);
    if(Paused)
    {
        Buttons.Reset();Box(0,0,1600,900,Ink,.88f);
        Label(TEXT("ПАУЗА"),800,280,62,Paper,Italic,.5);
        Button(Cmd::Resume,TEXT("Продолжить"),600,360,400,64,Mint,Ink);
        Button(Cmd::Start,TEXT("С начала"),600,444,400,64);
        Button(Cmd::Back,Song->Exercise?TEXT("К меню"):TEXT("К редактору"),600,528,400,64);
    }
}
void APulseScreen::DrawOutcome()
{
    Artwork(0,0,1600,900);Box(0,0,1600,900,Ink,.28f);
    Box(0,0,1600,88,Ink);Brand();
    Label(Demo?TEXT("Результат показа"):TEXT("Результат"),370,44,32);
    Box(315,184,970,542,Ink,.96f,12);
    Label(Song->Title,800,260,36,Paper,Heavy,.5,840);
    Label(FString::Printf(TEXT("%d"),Round.score),800,378,114,Mint,Italic,.5,832);
    Label(FString::Printf(TEXT("Точность   %.1f %%      Серия   %d      Сыграно   %d / %d"),
        Round.accuracy(),Round.best,Round.hits,Round.hits+Round.misses),800,488,27,Paper,TEXT("Bold"),.5,855);
    Label(FString::Printf(TEXT("Точно   %d       Пропуски   %d       Лишние щипки   %d"),Round.perfect,Round.misses,Round.extra),
        800,541,21,Muted,TEXT("Bold"),.5);
    if(TotalChords)Label(FString::Printf(TEXT("Полных аккордов    %d / %d"),FullChords,TotalChords),800,578,20,Mint,Heavy,.5);
    Button(Cmd::Back,Song->Exercise?TEXT("К меню"):TEXT("К редактору"),467,606,280,64,Pane,Paper,0,22);
    Button(Cmd::Start,TEXT("Ещё раз"),772,606,361,64,Orange,Ink,0,22);
}
void APulseScreen::DrawConfirm()
{
    Buttons.Reset();Box(0,0,1600,900,Ink,.8f);
    Box(380,305,840,290,Pane,1,12);
    Label(TEXT("Сохранить правки в карте?"),800,391,37,Paper,Heavy,.5);
    Button(Cmd::Cancel,TEXT("Остаться"),424,469,202,64,Border);
    Button(Cmd::Discard,TEXT("Пропустить"),644,469,223,64,Border);
    Button(Cmd::Confirm,TEXT("Сохранить"),885,469,280,64,Mint,Ink);
}

void APulseScreen::DrawTuner()
{
    Artwork(0,0,1600,900);
    Box(0,0,1600,900,Ink,.43f);
    Box(0,0,1600,88,Ink);
    Brand();
    Label(TEXT("Тюнер"),370,44,32);
    Label(TEXT("СТАНДАРТНЫЙ СТРОЙ    /    ЛЯ  440 Гц"),998,44,17,Muted,Heavy,1);
    Button(Cmd::Hear,TEXT("Свободная игра"),1030,18,275,52,Pane,Mint,0,21);
    Button(Cmd::TuneBack,TEXT("Назад"),1330,18,230,52);
    Box(40,119,1520,422,Ink,.96f,14);
    const auto& T=Detector.pitch();
    const int Row=Target>=0?Target:T.valid()?Guitar::nearestOpen(T.frequency):5;
    const bool Locked=T.valid() && std::abs(Guitar::cents(T.frequency,Guitar::open[Row]))<=5;
    const double Diff=T.valid()?Guitar::cents(T.frequency,Guitar::open[Row]):0.;
    const uint32 State=Locked?Mint:0xFFAA63;
    Label(DemoTune?TEXT("СИНТЕТИЧЕСКИЙ ПРИМЕР"):Pickup.running()?TEXT("ВХОД ГИТАРЫ"):TEXT("ВЫБЕРИТЕ ИСТОЧНИК"),84,172,18,Mint,Heavy);
    Label(T.valid()?PitchLetter(T.midi):TEXT("—"),78,267,95,Paper,Italic,0,319);
    Label(T.valid()?FString::Printf(TEXT("%s    ·    %.2f Гц"),*PitchName(T.midi),T.frequency):TEXT("Ожидание сигнала"),
          85,353,24,Paper,Heavy,0,345);
    Label(T.valid()?FString::Printf(TEXT("Цель    %s    /    %.2f Гц"),*PitchLetter(Guitar::open[Row]),Guitar::hz(Guitar::open[Row])):
          TEXT("Извлеките звук одной струны"),85,399,19,Muted);
    Box(453,158,1,266,Border);
    Label(TEXT("НИЖЕ"),532,172,16,Muted);
    Label(TEXT("ВЫШЕ"),1495,172,16,Muted,Heavy,1);
    Label(T.valid()?(Locked?TEXT("В СТРОЮ"):Diff<0?TEXT("ПОДТЯНИТЕ"):TEXT("ОСЛАБЬТЕ")):
        Target<0?TEXT("АВТОВЫБОР СТРУНЫ"):FString::Printf(TEXT("СТРУНА  %d"),Target+1),1015,184,30,T.valid()?State:Paper,Heavy,.5);
    Box(967,243,96,79,Mint,.11f,5);
    for(int I=-25;I<=25;++I)
    {
        const float X=1015+I*19.f;
        const int Height=I==0?83:I%5==0?52:24;
        Box(X-1,320-Height,2,Height,I==0?Mint:Paper,I%5==0?1.f:.46f);
        if(I%5==0)Label(I==0?TEXT("0"):FString::Printf(TEXT("%+d"),I*2),X,347,17,I==0?Mint:Muted,Heavy,.5);
    }
    if(T.valid())
    {
        const float X=1015+float(FMath::Clamp(Diff,-50.,50.))*9.5f;
        Box(X-4,225,8,103,State,1,4);Box(X-11,222,22,10,State,1,4);
        Label(FString::Printf(TEXT("%+.1f цент."),Diff),1015,396,26,State,Heavy,.5);
    }
    else Label(TEXT("Шкала в центах"),1015,396,20,Muted,Heavy,.5);
    Button(Cmd::TuneTarget,TEXT("Авто"),80,452,160,60,Target<0?Mint:Pane,Target<0?Ink:Paper,-1,22);
    for(int I=0;I<6;++I)
    {
        const int R=5-I;
        const bool Active=Target==R || (Target<0 && T.valid() && Row==R);
        Button(Cmd::TuneTarget,FString::Printf(TEXT("%d   ·   %s    %s"),R+1,*PitchName(Guitar::open[R]),*PitchLetter(Guitar::open[R])),
            254+I*212,452,202,60,Active?Keys[R]:Pane,Active?Ink:Keys[R],R,21);
    }
    Box(40,562,1520,286,Ink,.98f,14);
    Label(TEXT("УСТРОЙСТВО ВВОДА"),81,603,16,Muted);
    Label(TEXT("КАНАЛ"),585,603,16,Muted);
    Label(TEXT("КОМПЕНСАЦИЯ ЗАДЕРЖКИ"),790,603,16,Muted);
    Label(TEXT("УРОВЕНЬ"),1207,603,16,Muted);
    const FString Name=Sources.IsValidIndex(Device)?Sources[Device]:FString(TEXT("Основной вход Windows"));
    Button(Cmd::Source,Name+TEXT("    ›"),80,627,489,53,Pane,Paper,0,20);
    Button(Cmd::InputChannel,Pickup.channels()==1?TEXT("Моно"):Channel==0?TEXT("Левый   ›"):TEXT("Правый   ›"),582,627,175,53);
    Button(Cmd::DelayDown,TEXT("−"),790,627,55,53);
    Label(FString::Printf(TEXT("%+d мс"),Delay),938,654,23,Paper,Heavy,.5);
    Button(Cmd::DelayUp,TEXT("+"),1030,627,55,53);
    const double Db=20*std::log10(FMath::Max(Detector.level(),.00001));
    const float Level=float(FMath::Clamp((Db+60.)/60.,0.,1.));
    Box(1207,648,290,11,Border,1,5);
    Box(1207,648,290*Level,11,Detector.clipped()?Orange:Mint,1,5);
    if(Detector.clipped())Label(TEXT("Снизьте усиление"),1498,602,16,Orange,Heavy,1);
    Button(Cmd::Connect,Pickup.running()?TEXT("Отключить вход"):TEXT("Подключить гитару"),80,710,367,62,Mint,Ink,0,23);
    Button(Cmd::TuneDemo,DemoTune?TEXT("Остановить пример"):TEXT("Пример настройки"),461,710,344,62,Border,Paper,0,22);
    Button(Cmd::ListenTone,TEXT("Эталонный звук"),820,710,275,62,Border,Paper,0,21);
    const int Ref=Target>=0?Target:T.valid()?Row:5;
    Label(FString::Printf(TEXT("Эталон    %s    /    %.2f Гц"),*PitchLetter(Guitar::open[Ref]),Guitar::hz(Guitar::open[Ref])),
        1498,740,21,Keys[Ref],Heavy,1);
    Label(SignalError.IsEmpty()?TEXT("1–6   выбрать струну       Пробел   эталонный звук       Для точной настройки используйте наушники"):SignalError,
        81,809,18,SignalError.IsEmpty()?Muted:Orange,TEXT("Regular"));
}

void APulseScreen::DrawHear()
{
    Artwork(0,0,1600,900);
    Box(0,0,1600,900,Ink,.29f);
    Box(0,0,1600,88,Ink);
    Brand();
    Label(TEXT("Свободная игра"),370,44,31,Paper,Heavy);
    Button(Cmd::Tune,TEXT("Тюнер"),1140,18,170,52,Pane,Mint,0,22);
    Button(Cmd::TuneBack,TEXT("Назад"),1330,18,230,52);
    Box(40,119,1520,301,Ink,.96f,12);
    const auto& Chord=HeardChord;
    const auto Shape=Chord.fingering();
    const auto Empty=Guitar::Chord{}.fingering();
    const bool Active=DemoTune || Pickup.running();
    const FString Source=DemoTune?TEXT("СИНТЕТИЧЕСКИЙ ПРИМЕР"):Pickup.running()?TEXT("ВХОД ГИТАРЫ"):
        Chord.count?TEXT("ПОСЛЕДНИЙ АККОРД"):TEXT("ВЫБЕРИТЕ ИСТОЧНИК");
    Label(Source,78,163,17,Mint,Heavy);
    Box(455,158,1,222,Border);
    if(Chord.count)
    {
        const bool Named=!Chord.name().empty();
        Label(Named?ChordName(Chord):TEXT("Созвучие"),74,251,Named?97:51,Paper,Italic,0,345);
        Label(ToneList(Chord),80,347,22,Muted,Heavy,0,349);
        for(int I=0;I<6;++I)
        {
            const int R=5-I,F=Shape[R];
            const float X=562+I*176;
            Label(FString::Printf(TEXT("%d-я струна"),R+1),X,167,18,Muted,Heavy,.5);
            Box(X-75,197,150,90,F>=0?Keys[R]:Pane,1,9);
            Label(F>=0?PitchLetter(Guitar::open[R]+F):TEXT("×"),X,242,F>=0?44:38,F>=0?Ink:Muted,Heavy,.5);
            Label(F<0?TEXT("Приглушить"):F?FString::Printf(TEXT("Лад  %d"),F):TEXT("Открытая"),
                  X,321,21,F>=0?Paper:Muted,Heavy,.5);
            for(int J=0;J<Chord.count;++J)
                if(F>=0 && Chord.tones[J].midi==Guitar::open[R]+F)
                    Label(FString::Printf(TEXT("%.1f Гц"),Chord.tones[J].frequency),X,363,18,Muted,TEXT("Bold"),.5);
        }
    }
    else
    {
        Label(TEXT("Аккорды"),76,248,62,Paper,Italic);
        Label(TEXT("Стандартный строй"),80,344,23,Muted);
        Label(Active?TEXT("Сыграйте аккорд"):TEXT("Подключите гитару или запустите пример"),508,214,35,Paper,Heavy,0,990);
        Label(TEXT("Здесь появятся название, ноты и частоты. На грифе — вариант аппликатуры."),510,289,23,Muted,TEXT("Regular"),0,982);
    }
    Box(0,449,1600,451,Ink,.96f);
    Label(TEXT("ГРИФ"),43,481,19,Paper,Heavy);
    Label(TEXT("Вариант аппликатуры     /     0 — открытая струна     /     × — приглушить"),158,481,18,Muted);
    Label(TEXT("УРОВЕНЬ"),1182,481,15,Muted,Heavy);
    Box(1291,476,263,10,Border,1,5);
    const double Level=Active?FMath::Clamp((20*std::log10(FMath::Max(Poly.level(),.00001))+60.)/60.,0.,1.):0.;
    Box(1291,476,263*Level,10,Mint,1,5);
    DrawNeck(520,Shape,Empty);
    const FString Name=Sources.IsValidIndex(Device)?Sources[Device]:FString(TEXT("Основной вход Windows"));
    Button(Cmd::Source,Name+TEXT("    ›"),41,795,521,56,Pane,Paper,0,20);
    Button(Cmd::InputChannel,Pickup.channels()==1?TEXT("Моно"):Channel==0?TEXT("Левый   ›"):TEXT("Правый   ›"),574,795,180,56);
    Button(Cmd::Connect,Pickup.running()?TEXT("Отключить вход"):TEXT("Подключить гитару"),771,795,382,56,Orange,Ink,0,22);
    Button(Cmd::TuneDemo,DemoTune?TEXT("Остановить пример"):TEXT("Пример аккордов"),1167,795,391,56,Mint,Ink,0,22);
    Label(SignalError.IsEmpty()?TEXT("Пробел   пример аккордов       Enter   вход гитары       T   тюнер       Esc   назад"):SignalError,
        45,876,16,SignalError.IsEmpty()?Muted:Orange,TEXT("Regular"));
}
