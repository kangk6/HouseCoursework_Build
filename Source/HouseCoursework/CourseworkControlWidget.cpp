#include "CourseworkControlWidget.h"
#include "CourseworkHUD.h"
#include "Widgets/SLeafWidget.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Misc/Paths.h"
#include "Input/Reply.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Fonts/FontMeasure.h"
#include "Fonts/FontCache.h"
#include "Misc/CommandLine.h"
#include "GeomTools.h"
#include "Algo/Reverse.h"
#include "MapWalls.inl"

namespace
{
const FLinearColor Ivory(.94f,.91f,.82f), Muted(.55f,.57f,.57f), Gold(.86f,.69f,.40f), Ink(.018f,.021f,.024f);
struct FControlHit { FSlateRect Rect; int32 Action; };

// Walkable zones follow the measured wall axes. Open-plan transitions use
// shared edges; stair landings and rooms with offset walls have concave outlines.
struct FEnvironmentZone { int32 Room, Floor; FVector2D Label; TArray<FVector2D> Outline; };
const FEnvironmentZone EnvironmentZones[] = {
    {2,0,{-1910,9400},{{-2170,9030},{-1630,9030},{-1630,9660},{-2260,9660},{-2260,9356},{-2170,9356}}},
    {0,0,{-2050,9790},{{-2387,9356},{-2260,9356},{-2260,9660},{-1630,9660},{-1630,10020},{-2470,10020},{-2470,9356}}},
    {7,0,{-2160,10535},{{-2430,10320},{-2268,10320},{-2268,10464},{-2095,10464},{-2095,10278},{-1885,10278},{-1885,10490},{-1630,10490},{-1630,10730},{-2430,10730}}},
    {5,0,{-1755,10215},{{-1885,10020},{-1630,10020},{-1630,10490},{-1885,10490}}},
    {8,0,{-2180,10175},{{-2470,10020},{-1885,10020},{-1885,10278},{-2095,10278},{-2095,10464},{-2268,10464},{-2268,10320},{-2470,10320}}},
    {1,1,{-2310,9300},{{-2470,9030},{-1903,9030},{-1903,9290},{-2185,9290},{-2185,9550},{-2470,9550}}},
    {3,1,{-1755,9220},{{-1903,9030},{-1630,9030},{-1630,9370},{-1903,9370}}},
    {6,1,{-2320,9695},{{-2470,9550},{-2185,9550},{-2185,9849},{-2470,9849}}},
    {4,1,{-1860,10490},{{-2103,10163},{-1630,10163},{-1630,10730},{-2103,10730}}},
    {8,1,{-2050,9900},{{-2185,9290},{-1903,9290},{-1903,9595},{-1630,9595},{-1630,10163},{-2103,10163},{-2103,10464},{-2268,10464},{-2268,10163},{-2470,10163},{-2470,9849},{-2185,9849}}}
};
FVector2D EnvironmentPoint(FVector2D World)
{
    return {325. + (World.Y - 9030.) * .39, 342. + (-1630. - World.X) * .39};
}
bool EnvironmentContains(const FEnvironmentZone& Zone, FVector2D Point)
{
    bool bInside = false;
    for (int32 I = 0, J = Zone.Outline.Num() - 1; I < Zone.Outline.Num(); J = I++)
    {
        const FVector2D A = EnvironmentPoint(Zone.Outline[I]), B = EnvironmentPoint(Zone.Outline[J]);
        if ((A.Y > Point.Y) != (B.Y > Point.Y) &&
            Point.X < A.X + (Point.Y - A.Y) * (B.X - A.X) / (B.Y - A.Y))
            bInside = !bInside;
    }
    return bInside;
}
}

class SCourseworkControl : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SCourseworkControl) {} SLATE_END_ARGS()
    void Construct(const FArguments&)
    {
        SetCanTick(false);
        FParse::Value(FCommandLine::Get(),TEXT("HouseTypography="),Typography);
        Typography=FMath::Clamp(Typography,0,4);
        bDetail=FParse::Param(FCommandLine::Get(),TEXT("HouseTypographyDetail"));
        bBodyDetail=FParse::Param(FCommandLine::Get(),TEXT("HouseBodyDetail"));
        FParse::Value(FCommandLine::Get(),TEXT("HouseBodyTypography="),BodyTypography);
        BodyTypography=FMath::Clamp(BodyTypography,0,3);
        RegisterActiveTimer(.1f,FWidgetActiveTimerDelegate::CreateLambda([this](double,float){if(Owner.IsValid()&&(Owner->GetPanel()==6||Owner->GetPanel()==7||Owner->GetPanel()==8||Owner->GetPanel()==9))Invalidate(EInvalidateWidgetReason::Paint);return EActiveTimerReturnType::Continue;}));
    }
    FSlateFontInfo FontFor(int32 Size,bool Headline=false,bool Number=false,int32 Variant=-1,int32 Body=-1) const
    {
        const int32 Style=Variant<0?Typography:Variant;
        if(Number)return FCoreStyle::GetDefaultFontStyle(Style==2?"Regular":"Light",Style>=3&&Size>=60?64:Size);
        FString File=Style==1?TEXT("LXGWNeoXiHei.ttf"):TEXT("SourceHanSansCN-Regular.otf");
        if(Style==2 && Headline && Size>=23)File=TEXT("SmileySans-Oblique.ttf");
        if(Style>=3)
        {
            const TCHAR* BodyFiles[]={TEXT("LXGWWenKai-Light.ttf"),TEXT("SourceHanSansCN-Regular.otf"),TEXT("LXGWNeoXiHei.ttf"),TEXT("SourceHanSerifCN-Light.otf")};
            File=BodyFiles[Body<0?BodyTypography:FMath::Clamp(Body,0,3)];
            if(Headline && Size>=23)
            {
                File=Style==4?TEXT("LongCang-Regular.ttf"):TEXT("LXGWWenKai-Light.ttf");
                Size=Size>=30?(Style==3?44:54):27;
            }
        }
        FSlateFontInfo Font(FPaths::ProjectContentDir()/TEXT("Slate/Fonts/")+File,Size);
        Font.LetterSpacing=Headline?(Style>=3?120:60):10;
        return Font;
    }
    FVector2D InkBounds(const FString& Text,const FSlateFontInfo& Font) const
    {
        // Align visible glyphs rather than the unequal ascender/descender boxes
        // of Chinese and Latin fonts. The short UI labels do not require ligatures.
        auto& Characters=FSlateApplication::Get().GetRenderer()->GetFontCache()->GetCharacterList(Font,1.f);
        float Top=MAX_flt,Bottom=-MAX_flt;
        for(TCHAR Character:Text)
        {
            const auto& Glyph=Characters.GetCharacter(Character,EFontFallback::FF_Max);
            if(!Glyph.Valid||Glyph.VSize==0)continue;
            const float Y=-Glyph.VerticalOffset+(Characters.GetMaxHeight()+Glyph.GlobalDescender)/Glyph.BitmapRenderScale;
            Top=FMath::Min(Top,Y);Bottom=FMath::Max(Bottom,Y+Glyph.VSize*Glyph.BitmapRenderScale);
        }
        return Top==MAX_flt?FVector2D(0,0):FVector2D(Top,Bottom);
    }
    void Configure(ACourseworkHUD* HUD) { Owner=HUD; }
    int32 Room=0;
    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(1600,900); }
    float Scale(const FGeometry& G) const { return FMath::Min(G.GetLocalSize().X/1600.f,G.GetLocalSize().Y/900.f); }
    FVector2D Origin(const FGeometry& G) const { return (G.GetLocalSize()-FVector2D(1600,900)*Scale(G))*.5f; }
    FVector2D DesignPoint(const FGeometry& G,FVector2D Absolute) const { return (G.AbsoluteToLocal(Absolute)-Origin(G))/Scale(G); }
    void SyncTimeDraft()const
    {
        if(Owner.IsValid()&&DraftRevision!=Owner->GetTimeEditorRevision())
        {DraftRevision=Owner->GetTimeEditorRevision();DraftHour=Owner->GetDaylightHour();DraftFixed=!Owner->IsTimeFlowing();DraftMinutes=Owner->GetTimeDayMinutes();}
    }
    void DialAt(FVector2D P)
    {
        SyncTimeDraft();const FVector2D D=P-FVector2D(930,440);
        if(D.SizeSquared()<80*80)return;
        const float H=float(FCourseworkClock::Wrap((FMath::Atan2(D.Y,D.X)-PI/2)*24/(2*PI)));
        DraftHour=float(FCourseworkClock::Wrap(FMath::RoundToInt(H*60)/60.0));
        Invalidate(EInvalidateWidgetReason::Paint);
    }
    TArray<FControlHit> Targets() const
    {
        TArray<FControlHit> H;
        auto Add=[&](float X,float Y,float R,float B,int32 A){H.Add({FSlateRect(X,Y,R,B),A});};
        Add(286,16,376,85,6);Add(406,16,496,85,7);Add(526,16,616,85,8);Add(646,16,736,85,9);Add(1280,16,1400,78,101);Add(1480,16,1544,78,4);Add(1420,838,1554,898,100);
        if(!Owner.IsValid()) return H;
        const int32 Mode=Owner->GetPanel();
        if(Mode==6){for(int32 I=0;I<CourseworkRooms::Count;++I)Add(52,CourseworkRooms::RowY(I),246,CourseworkRooms::RowY(I)+62,110+CourseworkRooms::DisplayOrder[I]);Add(296,455,690,535,200);Add(456,575,682,625,211);Add(300,575,440,625,212);for(int32 I=0;I<3;++I)Add(1004+180*I,119,1176+180*I,169,213+I);}
        if(Mode==6){Add(904,342,1198,420,701);Add(1214,342,1516,420,702);if(Owner->GetSmartLightingScene())Add(1330,253,1516,305,700);}
        if(Mode==8)
        {
            Add(850,119,965,169,520);Add(975,119,1090,169,521);
            Add(1100,119,1215,169,523);
            if(Owner->GetEnergyPage()==0)
            {
                for(int32 I=0;I<CourseworkRooms::Count;++I)Add(52,CourseworkRooms::RowY(I),246,CourseworkRooms::RowY(I)+62,110+CourseworkRooms::DisplayOrder[I]);
                Add(900,314,1072,354,506);
                if(!Owner->IsEnergySuspended())Add(414,736,524,780,522);
                Add(1330,736,1510,780,503);
            }
            else if(Owner->GetEnergyPage()==1&&!Owner->IsSafetyDrillRunning())
            {
                for(int32 I=0;I<Owner->GetApplianceCount();++I)Add(1300,248+108*I,1505,304+108*I,800+I);
            }
            else if(Owner->GetEnergyPage()==2&&!Owner->IsEnergySuspended())Add(1290,209,1506,259,524);
        }
        if(Mode==9)
        {
            for(int32 I=0;I<4;++I)Add(48,195+52*I,246,242+52*I,640+I);
            if(Owner->GetComfortPage()==3)
            {
                for(int32 I=0;I<2;++I)Add(324+105*I,227,422+105*I,274,880+I);
                for(int32 I=0;I<3;++I)Add(612+130*I,227,732+130*I,274,882+I);
                if(!Owner->IsSafetyDrillRunning()&&Owner->GetRoomWindowCount(Room)>0)
                {
                    Add(1045,612,1240,664,650);
                    Add(1260,612,1455,664,651);
                }
            }
        }
        if(Mode==9&&Owner->GetComfortPage()==1){for(int32 I=0;I<CourseworkRooms::Count;++I)Add(52,405+41*I,246,444+41*I,110+CourseworkRooms::DisplayOrder[I]);if(!Owner->IsSafetyDrillRunning()){Add(1050,552,1380,608,652);Add(1300,119,1516,169,653);if(Owner->GetRoomWindowCount(Room)>0){Add(300,552,550,608,650);Add(566,552,816,608,651);Add(300,686,550,738,654);}}}
        if(Mode==9&&Owner->GetComfortPage()==2&&!Owner->IsSafetyDrillRunning()){Add(1300,119,1516,169,860);for(int32 I=0;I<4;++I)Add(300+260*I,560,540+260*I,632,861+I);}
        if(Mode==9&&Owner->GetComfortPage()==0){SyncTimeDraft();Add(780,725,1070,777,624);Add(1250,725,1460,777,626);for(int32 I=0;I<3;++I)Add(300+128*I,453,420+128*I,501,630+I);if(!Owner->IsSafetyDrillRunning())Add(300,680,550,732,621);}
        if(Mode==1) for(int32 I=0;I<6;++I) Add(300,288+I*64,682,347+I*64,300+I);
        if(Mode==4){Add(296,325,690,395,220);Add(296,496,690,566,221);Add(300,640,480,692,216);Add(520,640,730,692,305);}
        if(Mode==7){Add(300,585,560,641,!Owner->IsSafetyDrillRunning()?400:Owner->CanFinishSafety()?401:402);if(Owner->GetSafetyState()>=2)Add(300,695,560,751,403);}
        return H;
    }
    int32 Hit(FVector2D P) const
    {
        if(Owner.IsValid()&&Owner->GetPanel()==9)
        {
            if(Owner->GetComfortPage()==0)
            {
                const float R=FVector2D::Distance(P,FVector2D(930,440));
                if(R>=140&&R<=258)return 600;
            }
            if(Owner->GetComfortPage()==3)
                for(const auto& Zone:EnvironmentZones)
                    if(Zone.Floor==EnvironmentFloor&&EnvironmentContains(Zone,P))return 110+Zone.Room;
        }
        for(const auto& H:Targets())if(H.Rect.ContainsPoint(P))return H.Action;
        return INDEX_NONE;
    }
    void ValueAt(int32 Action,float X)
    {
        if(!Owner.IsValid())return;
        const float T=FMath::Clamp((X-300.f)/382.f,0.f,1.f);
        if(Action==200) Owner->SetRoomLighting(Room,T>0,T);
        if(Action==220)Owner->ApplySensitivity(.25f+1.75f*T);
        if(Action==221)Owner->ApplySpeed(.5f+1.5f*T);
        Invalidate(EInvalidateWidgetReason::Paint);
    }
    bool Activate(FVector2D P)
    {
        if(!Owner.IsValid())return false;
        const int32 A=Hit(P);if(A<0)return false;
        if(A==4||A==6||A==7||A==8||A==9)Owner->SetPanel(A);
        else if(A==101)Owner->ToggleMap();
        else if(A==100)Owner->SetPanel(0);
        else if(A>=110&&A<110+CourseworkRooms::Count)
        {
            Room=A-110;
            if(Owner->GetPanel()==9&&Owner->GetComfortPage()==3)EnvironmentRoom[EnvironmentFloor]=Room;
        }
        else if(A==211)Owner->SetRoomLighting(Room,!Owner->IsRoomLightOn(Room),Owner->GetSmartLightingScene()?Owner->GetRoomRestoreBrightness(Room):(Owner->IsRoomLightOn(Room)?Owner->GetRoomBrightness(Room):Owner->GetRoomRestoreBrightness(Room)));
        else if(A==212)Owner->ResetRoomLighting(Room);
        else if(A==213||A==214)Owner->SetAllRoomLighting(A==213);
        else if(A==215)Owner->ResetAllRoomLighting();
        else if(A==216){Owner->ApplySensitivity(1);Owner->ApplySpeed(1);}
        else if(A==700)Owner->SetSmartLightingScene(0);
        else if(A==701||A==702){const int32 Scene=A-700;Owner->SetSmartLightingScene(Owner->GetSmartLightingScene()==Scene?0:Scene);if(A==702)Room=4;}
        else if(A>=610&&A<=613){const float Hours[]={8,12,17,21};Owner->SetDaylightHour(Hours[A-610]);}
        else if(A>=640&&A<=643)
        {
            Owner->SelectComfortPage(A-640);
            if(A==643)Room=EnvironmentRoom[EnvironmentFloor];
        }
        else if(A==650||A==651)Owner->SetRoomWindows(Room,A==650);
        else if(A==652)Owner->ToggleAirflowDisplay();
        else if(A==653)Owner->CloseAllWindows();
        else if(A==654&&Owner->GetRoomWindowCount(Room)>0)Owner->ObserveVentilation(Room);
        else if(A==620)Owner->SetDaylightHour(12);
        else if(A==624){SyncTimeDraft();DraftFixed=!DraftFixed;}
        else if(A==626){SyncTimeDraft();if(!Owner->IsSafetyDrillRunning()&&Owner->SetDaylightHour(DraftHour)){Owner->SetTimeFlowing(!DraftFixed);Owner->SetTimeDayMinutes(DraftMinutes);}}
        else if(A>=630&&A<=632){SyncTimeDraft();const float Minutes[]={6,24,60};DraftMinutes=Minutes[A-630];}
        else if(A==621)Owner->ObserveDaylight();
        else if(A==520||A==521)Owner->SelectEnergyPage(A-520);
        else if(A==522)Owner->ResetEnergyMeter();
        else if(A==523)Owner->SelectEnergyPage(2);
        else if(A==524)Owner->ToggleBattery();
        else if(A==880||A==881){EnvironmentFloor=A-880;Room=EnvironmentRoom[EnvironmentFloor];}
        else if(A>=882&&A<=884)EnvironmentMetric=A-882;
        else if(A>=800&&A<820)Owner->ToggleAppliance(A-800);
        else if(A==860)Owner->ToggleAutomaticWeather();
        else if(A>=861&&A<=864)Owner->ChooseWeather(A-861);
        else if(A==500||A==501)Owner->ApplyEnergyScenario(A==501);
        else if(A==502)Owner->RestoreEnergyComparison();
        else if(A==503)Owner->OpenEnergyMap();
        else if(A==506)Owner->SetPanel(6);
        else if(A>=510&&A<=512)Owner->SetEnergyHours(A==510?1.f:A==511?4.f:8.f);
        else if(A==400)Owner->TriggerKitchenAlarm();
        else if(A==401)Owner->HandleKitchenAlarm();
        else if(A==402)Owner->ResetKitchenAlarm();
        else if(A==403)Owner->ToggleMap();
        else if(A>=300&&A<=304)Owner->GoToLocation(A-300);
        else if(A==305)Owner->SetPanel(3);
        else if(A==600)DialAt(P);
        else if(A==200||A==220||A==221)ValueAt(A,P.X);
        Invalidate(EInvalidateWidgetReason::Paint);return true;
    }
    virtual FReply OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E) override
    {
        if(E.GetEffectingButton()!=EKeys::LeftMouseButton)return FReply::Unhandled();
        const FVector2D P=DesignPoint(G,E.GetScreenSpacePosition());const int32 A=Hit(P);
        Activate(P);
        if((A==200 && Owner.IsValid())||A==220||A==221||A==600)
        { Drag=A;return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this)); }
        if(Owner.IsValid()&&Owner->GetPanel()==0)return FReply::Handled();
        return FReply::Handled().SetUserFocus(SharedThis(this));
    }
    virtual FReply OnMouseButtonUp(const FGeometry& G,const FPointerEvent& E) override
    {
        if(E.GetEffectingButton()!=EKeys::LeftMouseButton)return FReply::Unhandled();
        if(Drag==600)DialAt(DesignPoint(G,E.GetScreenSpacePosition()));else if(Drag>=0)ValueAt(Drag,DesignPoint(G,E.GetScreenSpacePosition()).X);
        Drag=INDEX_NONE;return FReply::Handled().ReleaseMouseCapture();
    }
    virtual FReply OnMouseMove(const FGeometry& G,const FPointerEvent& E) override
    {
        const FVector2D P=DesignPoint(G,E.GetScreenSpacePosition());Hover=Hit(P);
        if(Drag==600)DialAt(P);else if(Drag>=0)ValueAt(Drag,P.X);
        Invalidate(EInvalidateWidgetReason::Paint);return FReply::Handled();
    }
    virtual void OnMouseLeave(const FPointerEvent& E) override { Hover=INDEX_NONE;Invalidate(EInvalidateWidgetReason::Paint);SLeafWidget::OnMouseLeave(E); }
    virtual void OnMouseCaptureLost(const FCaptureLostEvent& E) override { Drag=INDEX_NONE;SLeafWidget::OnMouseCaptureLost(E); }
    virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent& E) override
    {
        if(!Owner.IsValid())return FReply::Unhandled();
        if(E.GetKey()==EKeys::Tab||E.GetKey()==EKeys::Escape){Owner->SetPanel(0);return FReply::Handled();}
        if(Owner->GetPanel()==9&&Owner->GetComfortPage()==0&&(E.GetKey()==EKeys::Left||E.GetKey()==EKeys::Right))
        {SyncTimeDraft();DraftHour=float(FCourseworkClock::Wrap(DraftHour+(E.GetKey()==EKeys::Right?.25f:-.25f)));Invalidate(EInvalidateWidgetReason::Paint);return FReply::Handled();}
        if(Owner->GetPanel()==6)
        {
            if(E.GetKey()==EKeys::Up||E.GetKey()==EKeys::Down){Room=CourseworkRooms::DisplayOrder[(CourseworkRooms::DisplayIndex(Room)+CourseworkRooms::Count+(E.GetKey()==EKeys::Down?1:-1))%CourseworkRooms::Count];Invalidate(EInvalidateWidgetReason::Paint);return FReply::Handled();}
            if(E.GetKey()==EKeys::Left||E.GetKey()==EKeys::Right){if(Owner->IsRoomLightOn(Room)){const float Next=FMath::Clamp(Owner->GetRoomBrightness(Room)+(E.GetKey()==EKeys::Right?.05f:-.05f),0.f,1.f);Owner->SetRoomLighting(Room,Next>0.f,Next);}Invalidate(EInvalidateWidgetReason::Paint);return FReply::Handled();}
            if(E.GetKey()==EKeys::Enter){Owner->SetRoomLighting(Room,!Owner->IsRoomLightOn(Room),Owner->GetSmartLightingScene()?Owner->GetRoomRestoreBrightness(Room):Owner->GetRoomBrightness(Room));Invalidate(EInvalidateWidgetReason::Paint);return FReply::Handled();}
        }
        return FReply::Unhandled();
    }
    virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool) const override
    {
        if(!Owner.IsValid())return Layer;
        const float S=Scale(G);const FVector2D O=Origin(G);const int32 Mode=Owner->GetPanel();
        const auto* White=FCoreStyle::Get().GetBrush("WhiteBrush");
        // Gradient and solid controls need distinct layers: Slate can batch boxes
        // separately from gradients on one layer regardless of submission order.
        auto Box=[&](float X,float Y,float W,float H,FLinearColor C){FSlateDrawElement::MakeBox(Out,Layer+1,G.ToPaintGeometry(FVector2D(W,H),FSlateLayoutTransform(S,O+FVector2D(X,Y)*S)),White,ESlateDrawEffect::None,C);};
        auto Line=[&](TArray<FVector2D> P,FLinearColor C,float Thickness=1.f){for(auto& V:P)V=O+V*S;FSlateDrawElement::MakeLines(Out,Layer+2,G.ToPaintGeometry(),P,ESlateDrawEffect::None,C,true,Thickness*S);};
        auto Text=[&](float X,float Y,const FString& T,int32 Size,FLinearColor C,bool Medium=false,bool Number=false,int32 Style=-1,int32 Body=-1){
            const FSlateFontInfo F=FontFor(Size,Medium,Number,Style,Body);
            FSlateDrawElement::MakeText(Out,Layer+3,G.ToPaintGeometry(FVector2D(1600,900),FSlateLayoutTransform(S,O+FVector2D(X,Y)*S)),T,F,ESlateDrawEffect::None,C);
        };
        auto Rect=[&](float X,float Y,float W,float H,FLinearColor C){Line({{X,Y},{X+W,Y},{X+W,Y+H},{X,Y+H},{X,Y}},C);};
        auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
        auto CenterText=[&](FSlateRect R,const FString& T,int32 Size,FLinearColor C,int32 Style=-1,int32 Body=-1){
            const auto Font=FontFor(Size,false,false,Style,Body);const float W=Measure->Measure(T,Font).X;const FVector2D InkRange=InkBounds(T,Font);
            Text((R.Left+R.Right-W)*.5f,(R.Top+R.Bottom-InkRange.X-InkRange.Y)*.5f,T,Size,C,false,false,Style,Body);
        };
        auto KeyHint=[&](float X,const FString& Key,const FString& Action,float CenterY=862,int32 Style=-1,int32 Body=-1){
            const float KeyW=54,KeyH=36,Gap=16;
            Rect(X,CenterY-KeyH*.5f,KeyW,KeyH,Hover==100?Gold:Muted);
            CenterText(FSlateRect(X,CenterY-KeyH*.5f,X+KeyW,CenterY+KeyH*.5f),Key,15,Ivory,Style,Body);
            const FVector2D Bounds=InkBounds(Action,FontFor(17,false,false,Style,Body));
            Text(X+KeyW+Gap,CenterY-(Bounds.X+Bounds.Y)*.5f,Action,17,Ivory,false,false,Style,Body);
        };
        if(bBodyDetail && Mode==6)
        {
            Box(0,0,1600,900,FLinearColor(.012f,.017f,.022f));
            Text(64,28,TEXT("正文对照 · 标题统一使用龙藏体"),20,Muted,false,false,0);
            const TCHAR* Names[]={TEXT("A · 文楷细字重 / 手写感"),TEXT("B · 思源黑体 / 清爽"),TEXT("C · 霞鹜新晰黑 / 舒展"),TEXT("D · 思源宋体细字重 / 书卷感")};
            for(int32 Body=0;Body<4;++Body)
            {
                const float X=64+(Body%2)*800,Y=94+(Body/2)*398;
                Text(X,Y,Names[Body],17,Gold,false,false,0);
                Text(X,Y+32,TEXT("室内灯光"),34,Ivory,true,false,4,Body);
                Text(X,Y+135,TEXT("客厅  /  一楼"),24,Ivory,false,false,4,Body);
                Text(X,Y+188,TEXT("亮度    照明    恢复默认"),22,Muted,false,false,4,Body);
                Line({{X,Y+247},{X+590,Y+247}},FLinearColor(.3f,.3f,.3f,.3f));
                KeyHint(X,TEXT("Tab"),TEXT("关闭"),Y+289,4,Body);
                const float W=70+Measure->Measure(TEXT("返回"),FontFor(17,false,false,4,Body)).X;
                KeyHint(X+590-W,TEXT("Esc"),TEXT("返回"),Y+289,4,Body);
            }
            Line({{800,94},{800,841}},FLinearColor(.3f,.3f,.3f,.22f));
            return Layer+4;
        }
        if(bDetail && Mode==6)
        {
            // Actual Slate component specimens, enlarged for comparison. No raster editing.
            Box(0,0,1600,900,FLinearColor(.012f,.017f,.022f));
            Text(64,32,TEXT("标题 / 控制区 / 按键提示"),20,Muted,false,false,0);
            Line({{800,118},{800,836}},FLinearColor(.3f,.3f,.3f,.22f));
            for(int32 Style=3;Style<=4;++Style)
            {
                const float X=64+(Style-3)*800;
                Text(X,95,Style==3?TEXT("温润手写 · 霞鹜文楷"):TEXT("轻盈行笔 · 龙藏体"),18,Gold,false,false,0);
                Text(X,143,TEXT("室内灯光"),34,Ivory,true,false,Style);
                Text(X,240,TEXT("客厅  /  一楼"),18,Muted,false,false,Style);
                Text(X,313,TEXT("亮度"),18,Muted,false,false,Style);
                Text(X,350,TEXT("70"),76,Ivory,false,true,Style);
                const float NW=Measure->Measure(TEXT("70"),FontFor(76,false,true,Style)).X;
                const float PY=350+InkBounds(TEXT("70"),FontFor(76,false,true,Style)).Y-InkBounds(TEXT("%"),FontFor(29,false,true,Style)).Y;
                Text(X+NW+9,PY,TEXT("%"),29,Muted,false,true,Style);
                Box(X,451,590,4,FLinearColor(.2f,.22f,.23f));Box(X,451,393,4,Gold);Box(X+386,444,14,18,Ivory);
                Text(X,477,TEXT("10%"),14,Muted,false,true,Style);Text(X+545,477,TEXT("100%"),14,Muted,false,true,Style);
                Text(X,549,TEXT("照明"),21,Ivory,false,false,Style);
                Rect(X+350,534,226,50,Muted);Box(X+464,535,111,48,Ivory);
                CenterText(FSlateRect(X+350,534,X+463,584),TEXT("关"),18,Muted,Style);
                CenterText(FSlateRect(X+463,534,X+576,584),TEXT("开"),18,Ink,Style);
                Text(X,642,TEXT("恢复默认"),18,Muted,false,false,Style);
                Line({{X,720},{X+590,720}},FLinearColor(.3f,.3f,.3f,.25f));
                KeyHint(X,TEXT("Tab"),TEXT("关闭"),774,Style);
                const float W=70+Measure->Measure(TEXT("返回"),FontFor(17,false,false,Style)).X;
                KeyHint(X+590-W,TEXT("Esc"),TEXT("返回"),774,Style);
            }
            return Layer+4;
        }
        auto House=[&](float X,float Y,FLinearColor C){Line({{X,Y+12},{X+13,Y},{X+26,Y+12},{X+23,Y+12},{X+23,Y+28},{X+15,Y+28},{X+15,Y+18},{X+10,Y+18},{X+10,Y+28},{X+3,Y+28},{X+3,Y+12}},C,1.6f);};
        auto Slider=[&](float Y,float T,bool Enabled){
            const FLinearColor Active=Enabled?Gold:Muted;Box(300,Y,382,5,FLinearColor(.20f,.22f,.23f));Box(300,Y,382*T,5,Active);Box(292+382*T,Y-7,16,19,Enabled?Ivory:Muted);
            for(int32 I=0;I<5;++I)Line({{300+95.5f*I,Y+19},{300+95.5f*I,Y+25}},FLinearColor(.35f,.36f,.36f));
        };
        // A smooth gradient keeps the TV/wall pattern from competing with controls.
        TArray<FSlateGradientStop> Stops;
        for(int32 I=0;I<=16;++I){const float X=100.f*I;Stops.Emplace(FVector2f(X,0),FLinearColor(.006f,.008f,.012f,.97f*(1.f-FMath::SmoothStep(590.f,1000.f,X))));}
        FSlateDrawElement::MakeGradient(Out,Layer,G.ToPaintGeometry(FVector2D(1600,900),FSlateLayoutTransform(S,O)),Stops,Orient_Vertical);
        Box(0,86,1600,738,FLinearColor(.006f,.010f,.016f,.58f));
        Box(0,0,1600,86,FLinearColor(0,0,0,.78f));Line({{0,86},{1600,86}},FLinearColor(.5f,.5f,.48f,.25f));
        const FVector2D HeaderInk=InkBounds(TEXT("住宅控制"),FontFor(23,true));
        Text(56,43-(HeaderInk.X+HeaderInk.Y)*.5f,TEXT("住宅控制"),23,Ivory,true);Line({{227,33},{227,61}},Muted);
        const int32 Modes[]={6,7,8,9};const TCHAR* Tabs[]={TEXT("智慧"),TEXT("安全"),TEXT("绿色"),TEXT("舒适")};
        for(int32 I=0;I<4;++I){const float X=300+120.f*I;const bool Selected=Mode==Modes[I];if(Hover==Modes[I])Box(X-14,16,86,62,FLinearColor(1,1,1,.045f));const FVector2D TabInk=InkBounds(Tabs[I],FontFor(20));Text(X,43-(TabInk.X+TabInk.Y)*.5f,Tabs[I],20,Selected?Ivory:Muted);if(Selected)Box(X-10,82,66,3,Gold);}
        if(Hover==101)Box(1280,16,120,62,FLinearColor(1,1,1,.045f));
        CenterText(FSlateRect(1280,16,1400,78),TEXT("地图  M"),16,Hover==101?Ivory:Muted);
        // Draw the gear as vector lines: independent of font symbol coverage.
        if(Hover==4||Mode==4)Box(1480,16,64,62,FLinearColor(1,1,1,.045f));
        const FLinearColor GearColor=Mode==4?Gold:Hover==4?Ivory:Muted;
        TArray<FVector2D> Gear,Hub;
        for(int32 I=0;I<=32;++I){const float Angle=I*2*PI/32;const float Radius=(I%4==1||I%4==2)?12.f:9.f;Gear.Add(FVector2D(1512+FMath::Cos(Angle)*Radius,43+FMath::Sin(Angle)*Radius));}
        for(int32 I=0;I<=20;++I){const float Angle=I*2*PI/20;Hub.Add(FVector2D(1512+FMath::Cos(Angle)*4,43+FMath::Sin(Angle)*4));}
        Line(Gear,GearColor,1.4f);Line(Hub,GearColor,1.4f);
        if(Mode==6)
        {
            int32 EnabledRooms=0;for(int32 I=0;I<CourseworkRooms::Count;++I)if(Owner->IsRoomLightOn(I))++EnabledRooms;
            Box(884,108,660,78,FLinearColor(.012f,.016f,.020f,.88f));
            Text(904,132,TEXT("全屋"),17,Ivory);
            const TCHAR* WholeLabels[]={TEXT("全部开启"),TEXT("全部关闭"),TEXT("恢复默认")};
            for(int32 I=0;I<3;++I)
            {
                const float X=1004+180.f*I;const bool Active=(I==0&&EnabledRooms==CourseworkRooms::Count)||(I==1&&EnabledRooms==0);
                if(Active||Hover==213+I)Box(X,119,172,50,FLinearColor(Gold.R,Gold.G,Gold.B,.12f));
                Rect(X,119,172,50,Active||Hover==213+I?Gold:Muted);
                CenterText(FSlateRect(X,119,X+172,169),WholeLabels[I],16,Active?Gold:Ivory);
            }
            if(Owner->GetLightingSaveStatus().Contains(TEXT("失败")))Text(1004,177,TEXT("灯光保存失败"),13,Gold);
            for(int32 I=0;I<CourseworkRooms::Count;++I)
            {
                const int32 ID=CourseworkRooms::DisplayOrder[I];const float Y=CourseworkRooms::RowY(I);const bool Selected=Room==ID;
                const FLinearColor C=Selected?Ink:Ivory;const auto& Item=CourseworkRooms::Get(ID);
                if(Selected)Box(52,Y,194,62,Ivory);else if(Hover==110+ID)Box(52,Y,194,62,FLinearColor(1,1,1,.065f));
                House(68,Y+20,C);Text(115,Y+2,Item.Name,19,C);Text(115,Y+33,Item.Floor,12,Selected?Ink:Muted);
                if(Owner->IsRoomLightOn(ID))Box(232,Y+28,3,6,Selected?Ink:Gold);
            }
            const auto& SelectedRoom=CourseworkRooms::Get(Room);

            Text(300,197,SelectedRoom.Name,34,Ivory,true);
            Text(300,314,TEXT("亮度"),17,Muted);
            const bool On=Owner->IsRoomLightOn(Room);const float Brightness=On?Owner->GetRoomBrightness(Room):Owner->GetRoomRestoreBrightness(Room);
            const FString Number=FString::FromInt(FMath::RoundToInt((On?Brightness:0)*100));
            Text(298,344,Number,76,On?Ivory:Muted,false,true);
            const float NumberWidth=Measure->Measure(Number,FontFor(76,false,true)).X;
            const float PercentY=344+InkBounds(Number,FontFor(76,false,true)).Y-InkBounds(TEXT("%"),FontFor(29,false,true)).Y;
            Text(298+NumberWidth+7,PercentY,TEXT("%"),29,Muted,false,true);
            TArray<FVector2D> Circle;for(int32 I=0;I<=32;++I){const float A=I*2*PI/32;Circle.Add(FVector2D(648+15*FMath::Cos(A),393+15*FMath::Sin(A)));}Line(Circle,On?Gold:Muted,1.5f);
            for(int32 I=0;I<8;++I){const float A=I*PI/4;Line({{648+23*FMath::Cos(A),393+23*FMath::Sin(A)},{648+30*FMath::Cos(A),393+30*FMath::Sin(A)}},On?Gold:Muted,1.5f);}
            Slider(477,On?Brightness:0,true);Text(300,503,TEXT("0%"),13,Muted,false,true);Text(652,503,TEXT("100%"),13,Muted,false,true);
            Rect(456,575,226,50,On?Gold:Muted);CenterText(FSlateRect(456,575,682,625),On?TEXT("关闭照明"):TEXT("开启照明"),18,On?Gold:Ivory);
            CenterText(FSlateRect(300,575,440,625),TEXT("恢复默认"),16,Hover==212?Gold:Muted);
            // Lifestyle controls occupy the existing unused right column.
            // Keep the established typefaces, margins and understated palette.
            Box(884,238,660,Owner->GetSmartLightingScene()?310:210,FLinearColor(.012f,.016f,.020f,.90f));
            Text(906,260,TEXT("生活照明"),27,Ivory,true);
            const int32 Scene=Owner->GetSmartLightingScene();
            if(Scene)CenterText(FSlateRect(1330,253,1516,305),TEXT("退出场景"),16,Hover==700?Gold:Muted);
            const TCHAR* SceneNames[]={TEXT("就寝起夜"),TEXT("阅读助手")};
            for(int32 I=0;I<2;++I)
            {
                const float X=I?1214:904;const float W=I?302:294;const bool Selected=Scene==I+1;
                if(Selected||Hover==701+I)Box(X,342,W,78,FLinearColor(Gold.R,Gold.G,Gold.B,.10f));
                Rect(X,342,W,78,Selected?Gold:Muted);
                CenterText(FSlateRect(X,342,X+W,420),SceneNames[I],22,Selected?Gold:Ivory);
            }
            if(Scene)Text(906,462,Owner->GetSmartLightingStatus(),20,Gold);

        }
        else if(Mode==8)
        {
            Box(272,110,1270,686,FLinearColor(.010f,.014f,.019f,.92f));
            const FLinearColor Green(.53f,.73f,.61f),Idle(.27f,.30f,.32f),Track(.30f,.33f,.35f,.42f),HistoryBar(.78f,.74f,.64f,.92f),Divider(.30f,.32f,.33f,.42f);
            auto RightText=[&](float RightX,float Y,const FString& Str,int32 Size,FLinearColor C,bool Number=false){
                const float W=Measure->Measure(Str,FontFor(Size,false,Number)).X;
                Text(RightX-W,Y,Str,Size,C,false,Number);
            };
            auto MetricReadout=[&](float X,float Y,const FString& Value,const FString& Unit,int32 ValSize,int32 UnitSize,FLinearColor ValColor){
                const auto NF=FontFor(ValSize,false,true),UF=FontFor(UnitSize,false,true);
                const float NW=Measure->Measure(Value,NF).X;
                const FVector2D NI=InkBounds(Value,NF),UI=InkBounds(Unit,UF);
                Text(X,Y,Value,ValSize,ValColor,false,true);
                Text(X+NW+10.f,Y+NI.Y-UI.Y,Unit,UnitSize,Muted,false,true);
            };
            auto PairReadout=[&](float AnchorX,float Y,const FString& Label,const FString& Value,const FString& Unit,FLinearColor LabelColor,FLinearColor ValColor,bool AlignRight){
                const auto LF=FontFor(15),VF=FontFor(17,false,true),UF=FontFor(13,false,true);
                const float LW=Measure->Measure(Label,LF).X,VW=Measure->Measure(Value,VF).X,UW=Measure->Measure(Unit,UF).X;
                const float Gap1=10.f,Gap2=6.f,Total=LW+Gap1+VW+Gap2+UW;
                const float X=AlignRight?(AnchorX-Total):AnchorX;
                const FVector2D LI=InkBounds(Label,LF),VI=InkBounds(Value,VF),UI=InkBounds(Unit,UF);
                Text(X,Y,Label,15,LabelColor);
                Text(X+LW+Gap1,Y+LI.Y-VI.Y,Value,17,ValColor,false,true);
                Text(X+LW+Gap1+VW+Gap2,Y+LI.Y-UI.Y,Unit,13,Muted,false,true);
            };
            if(Owner->GetEnergyPage()==0)for(int32 I=0;I<CourseworkRooms::Count;++I)
            {
                const int32 ID=CourseworkRooms::DisplayOrder[I];const float Y=CourseworkRooms::RowY(I);const bool Selected=ID==Room;
                if(Selected)Box(52,Y,194,62,Ivory);else if(Hover==110+ID)Box(52,Y,194,62,FLinearColor(1,1,1,.045f));
                House(68,Y+17,Selected?Ink:Muted);Text(116,Y+5,CourseworkRooms::Get(ID).Name,19,Selected?Ink:Ivory);
                Text(116,Y+34,FString::Printf(TEXT("%s  %.1f W"),CourseworkRooms::Get(ID).Floor,Owner->GetRoomDemandWatts(ID)),12,Selected?Ink:Muted);
                if(Owner->GetRoomDemandWatts(ID)>0)Box(232,Y+28,3,6,Selected?Ink:Gold);
            }
            Text(308,120,TEXT("家庭能源"),34,Ivory,true);
            const TCHAR* EnergyPages[]={TEXT("总览"),TEXT("家电"),TEXT("储能")};
            for(int32 I=0;I<3;++I){const float X=850+125.f*I;const bool Active=Owner->GetEnergyPage()==I;CenterText(FSlateRect(X,119,X+115,169),EnergyPages[I],18,Active?Ivory:Muted);if(Active)Box(X+12,172,91,2,Gold);}
            const int32 Minutes=FMath::FloorToInt(Owner->GetDaylightHour()*60)%1440;
            const FString ClockStr=FString::Printf(TEXT("%02d:%02d  %s"),Minutes/60,Minutes%60,Owner->IsTimeFlowing()?TEXT("流动"):TEXT("固定"));
            const float ClockW=Measure->Measure(ClockStr,FontFor(17)).X;
            RightText(1506,138,ClockStr,17,Muted);
            if(Owner->IsEnergySuspended())RightText(1506-ClockW-26.f,140,TEXT("累计已暂停"),15,Gold);
            const auto& Flow=Owner->GetSolarFlow();const auto& Meter=Owner->GetSolarMeter();
            if(Owner->GetEnergyPage()==0)
            {
                Text(308,208,Owner->IsSolarReady()?FString::Printf(TEXT("装机 %.2f kWp"),Owner->GetSolarRatedWatts()/1000.):TEXT("光伏设备未就绪"),15,Owner->IsSolarReady()?Muted:Gold);
                const FString SplitStr=FString::Printf(TEXT("照明 %.0f W    家电 %.0f W"),Owner->GetTotalWatts(),Owner->GetApplianceWatts());
                const float SplitW=Measure->Measure(SplitStr,FontFor(15)).X;
                Text(897-SplitW*.5f,208,SplitStr,15,Muted);
                auto FlowLine=[&](TArray<FVector2D> Path,double Watts,FLinearColor C)
                {
                    Line(Path,Watts>.01?FLinearColor(C.R,C.G,C.B,.52f):Idle,1.6f);
                    if(Watts<=.01)return;
                    const double Phase=FMath::Fmod(Meter.Seconds/60.*FMath::Clamp(18.+Watts*.018,18.,50.),48.);
                    double Offset=0;
                    for(int32 I=1;I<Path.Num();++I)
                    {
                        const FVector2D A=Path[I-1],D=Path[I]-A,Dir=D.GetSafeNormal(),Side(-Dir.Y,Dir.X);
                        const double Length=D.Size();
                        for(double T=Phase-FMath::FloorToDouble((Phase-Offset)/48.)*48.-Offset;T<Length-7;T+=48.)
                            if(T>7){const FVector2D P=A+Dir*T;Line({P-Dir*6-Side*4,P,P-Dir*6+Side*4},C,1.6f);}
                        Offset+=Length;
                    }
                };
                const bool Exporting=Flow.Export>.01,Importing=Flow.Import>.01;
                const FVector2D Bus(897,262);
                FlowLine({{468,308},{468,262},Bus},Flow.Generation,Green);
                if(Exporting)FlowLine({Bus,{1326,262},{1326,308}},Flow.Export,Green);
                else FlowLine({{1326,308},{1326,262},Bus},Flow.Import,Gold);
                FlowLine({Bus,{897,308}},Flow.Load,Ivory);
                if(Owner->GetBattery().bEnabled)
                {
                    const bool Discharging=Flow.DischargeWatts>.01;
                    const FVector2D Branch(1090,262), BatteryNode(1090,227);
                    FlowLine(Discharging?TArray<FVector2D>{BatteryNode,Branch,Bus}:TArray<FVector2D>{Bus,Branch,BatteryNode},
                        Discharging?Flow.DischargeWatts:Flow.ChargeWatts,Gold);
                    Text(1103,219,TEXT("电池"),14,Gold);
                }
                Box(893,258,8,8,Flow.Load+Flow.Export+Flow.ChargeWatts>.01?Ivory:Idle);
                const FLinearColor GridColor=Exporting?Green:Importing?Gold:Muted;
                Box(356,326,3,86,Green);
                Text(374,324,TEXT("屋顶光伏"),16,Muted);
                MetricReadout(374,356,FString::Printf(TEXT("%.0f"),Flow.Generation),TEXT("W"),44,17,Green);
                Box(760,326,3,86,Ivory);
                Text(778,324,TEXT("住宅用电"),16,Muted);
                RightText(1066,324,FString::Printf(TEXT("%s照明  →"),CourseworkRooms::Get(Room).Name),15,Hover==506?Gold:Ivory);
                MetricReadout(778,356,FString::Printf(TEXT("%.1f"),Flow.Load),TEXT("W"),44,17,Ivory);
                Box(1190,326,3,86,Exporting?Green:Importing?Gold:Idle);
                Text(1208,324,TEXT("电网"),16,Muted);
                RightText(1456,324,Exporting?TEXT("余电输出"):Importing?TEXT("电网补电"):TEXT("无交换"),15,GridColor);
                MetricReadout(1208,356,FString::Printf(TEXT("%.0f"),Exporting?Flow.Export:Flow.Import),TEXT("W"),44,17,GridColor);
                Line({{308,442},{1506,442}},Divider);
                Text(308,464,TEXT("本次累计"),16,Muted);
                RightText(820,466,Owner->GetEnergyDurationText(),15,Muted);
                MetricReadout(308,496,FString::Printf(TEXT("%.3f"),Meter.Load),TEXT("kWh"),42,17,Ivory);
                Box(308,570,512,10,Track);
                if(Meter.Load>1e-9)
                {
                    const float SelfW=FMath::Clamp(float(Meter.SelfUse/Meter.Load),0.f,1.f)*512.f;
                    const float BatteryW=FMath::Clamp(float(Meter.DischargeKWh/Meter.Load),0.f,1.f)*512.f;
                    const float ImpW=FMath::Clamp(float(Meter.Import/Meter.Load),0.f,1.f)*512.f;
                    if(SelfW>.5f)Box(308,570,SelfW,10,Green);
                    if(BatteryW>.5f)Box(308+SelfW,570,BatteryW,10,FLinearColor(.51f,.72f,.79f));
                    if(ImpW>.5f)Box(308+SelfW+BatteryW,570,FMath::Min(ImpW,512.f-SelfW-BatteryW),10,Gold);
                }
                PairReadout(308,592,TEXT("光伏自用"),FString::Printf(TEXT("%.3f"),Meter.SelfUse),TEXT("kWh"),Green,Green,false);
                PairReadout(820,592,TEXT("电网供电"),FString::Printf(TEXT("%.3f"),Meter.Import),TEXT("kWh"),Gold,Gold,true);
                Line({{308,642},{820,642}},Divider);
                PairReadout(308,658,TEXT("余电上网"),FString::Printf(TEXT("%.3f"),Meter.Export),TEXT("kWh"),Muted,Green,false);
                PairReadout(820,658,TEXT("光伏发电"),FString::Printf(TEXT("%.3f"),Meter.Generation),TEXT("kWh"),Muted,Ivory,true);
                if(Owner->GetBattery().bEnabled||Meter.DischargeKWh>0)
                    PairReadout(308,694,TEXT("电池供电"),FString::Printf(TEXT("%.3f"),Meter.DischargeKWh),TEXT("kWh"),Muted,FLinearColor(.51f,.72f,.79f),false);
                Text(886,464,TEXT("分项累计"),16,Muted);
                RightText(1506,466,TEXT("kWh"),14,Muted,true);
                for(int32 I=0;I<1+FCourseworkSolarMeter::ApplianceSlots;++I)
                {
                    const float Y=502+40.f*I;
                    const FString ItemName=I==0?TEXT("照明"):Owner->GetApplianceName(I-1);
                    const double ItemKWh=I==0?Meter.Lighting:Meter.GetApplianceKWh(I-1);
                    const float Ratio=Meter.Load>1e-9?FMath::Clamp(float(ItemKWh/Meter.Load),0.f,1.f):0.f;
                    Text(886,Y,ItemName,16,Ivory);
                    Box(1004,Y+10,404,8,Track);
                    if(Ratio*404.f>.5f)Box(1004,Y+10,Ratio*404.f,8,HistoryBar);
                    RightText(1506,Y+1,FString::Printf(TEXT("%.3f"),ItemKWh),17,ItemKWh>1e-9?Ivory:Muted,true);
                }
                Line({{308,726},{1506,726}},Divider);
                Text(308,746,TEXT("模拟估算"),14,Muted);
                const bool CanReset=!Owner->IsEnergySuspended();
                Text(424,745,TEXT("重置统计"),16,!CanReset?Muted:Hover==522?Gold:Ivory);
                RightText(1506,745,TEXT("楼层用电分布  →"),16,Owner->IsSafetyDrillRunning()?Muted:Hover==503?Gold:Ivory);
            }
            else if(Owner->GetEnergyPage()==2)
            {
                const auto& Battery=Owner->GetBattery();
                const bool Locked=Owner->IsEnergySuspended();
                const bool Charging=Flow.ChargeWatts>.01,Discharging=Flow.DischargeWatts>.01;
                const FLinearColor Storage(.51f,.72f,.79f);
                const TCHAR* State=Locked?TEXT("已暂停"):!Battery.bEnabled?TEXT("未启用"):
                    Charging?TEXT("光伏充电"):Discharging?TEXT("向住宅供电"):
                    Battery.StoredKWh>=Battery.CapacityKWh-.00001?TEXT("已充满"):
                    Battery.StoredKWh<=.00001?TEXT("电量已用尽"):TEXT("待机");
                Text(308,217,TEXT("家庭电池"),26,Ivory);
                Rect(1290,209,216,50,!Locked&&Hover==524?Gold:Muted);
                CenterText(FSlateRect(1290,209,1506,259),Battery.bEnabled?TEXT("停用储能"):TEXT("启用储能"),17,Locked?Muted:Ivory);
                Text(308,313,TEXT("剩余电量"),17,Muted);
                MetricReadout(308,352,FString::Printf(TEXT("%.1f"),100.*Battery.StoredKWh/Battery.CapacityKWh),TEXT("%"),55,21,Storage);
                Box(308,449,525,9,Track);
                const float Filled=float(Battery.StoredKWh/Battery.CapacityKWh)*525.f;
                if(Filled>0)Box(308,449,Filled,9,Storage);
                PairReadout(308,482,TEXT("已储电量"),FString::Printf(TEXT("%.3f / %.1f"),Battery.StoredKWh,Battery.CapacityKWh),TEXT("kWh"),Muted,Ivory,false);
                Text(962,313,State,19,Charging||Discharging?Storage:Muted);
                MetricReadout(962,352,FString::Printf(TEXT("%.0f"),Charging?Flow.ChargeWatts:Flow.DischargeWatts),TEXT("W"),55,19,Storage);
                PairReadout(962,482,TEXT("充放电功率上限"),FString::Printf(TEXT("%.1f"),Battery.LimitWatts/1000.),TEXT("kW"),Muted,Ivory,false);
                Line({{308,553},{1506,553}},Divider);
                PairReadout(308,590,TEXT("累计充入"),FString::Printf(TEXT("%.3f"),Meter.ChargeKWh),TEXT("kWh"),Muted,Storage,false);
                PairReadout(962,590,TEXT("累计供电"),FString::Printf(TEXT("%.3f"),Meter.DischargeKWh),TEXT("kWh"),Muted,Storage,false);
                Text(308,706,TEXT("模拟估算 · 余电优先充电，发电不足时由电池先补电"),16,Muted);
            }
            else
            {
                for(int32 I=0;I<Owner->GetApplianceCount();++I)
                {
                    const float Y=248+108.f*I;const bool On=Owner->IsApplianceOn(I),Locked=Owner->IsSafetyDrillRunning();
                    Text(308,Y,Owner->GetApplianceName(I),24,Ivory);
                    Text(308,Y+38,CourseworkRooms::Get(Owner->GetApplianceRoom(I)).Floor,13,Muted);
                    Text(580,Y+12,Owner->GetApplianceStatus(I),18,On?Gold:Muted);
                    RightText(912,Y+5,FString::Printf(TEXT("%.0f W"),Owner->GetAppliancePower(I)),26,Ivory,true);
                    PairReadout(1240,Y+14,TEXT("累计"),FString::Printf(TEXT("%.3f"),Meter.GetApplianceKWh(I)),TEXT("kWh"),Muted,Ivory,true);
                    Rect(1300,Y,205,56,!Locked&&Hover==800+I?Gold:Muted);
                    CenterText(FSlateRect(1300,Y,1505,Y+56),On?TEXT("关闭电源"):TEXT("接通电源"),17,Locked?Muted:Ivory);
                    Line({{308,Y+82},{1506,Y+82}},FLinearColor(.3f,.32f,.33f,.25f));
                }
                Line({{308,726},{1506,726}},Divider);
                Text(308,746,TEXT("模拟估算"),14,Muted);
                RightText(1506,746,TEXT("统计范围：九分区照明与四台已接入家电"),14,Muted);
            }
        }
        else if(Mode==7)
        {
            const int32 State=Owner->GetSafetyState();const bool Running=Owner->IsSafetyDrillRunning();
            const FLinearColor Alert(.93f,.39f,.22f),Safe(.52f,.72f,.61f),StatusColor=Owner->GetSafetyHazardStatus()==TEXT("预警已解除")?Safe:State>=2?Alert:Gold;
            Text(56,215,TEXT("厨房"),22,Ivory);
            Text(300,197,TEXT("疏散演练"),34,Ivory,true);
            Box(300,352,4,42,StatusColor);Text(323,347,Owner->GetSafetyStatus(),22,StatusColor);
            Text(300,413,TEXT("加热回路"),16,Muted);Text(605,413,Owner->GetSafetyDeviceStatus(),18,Ivory);
            Text(300,459,TEXT("厨房"),16,Muted);Text(605,459,Owner->GetSafetyHazardStatus(),18,StatusColor);
            Text(300,505,TEXT("烟感"),16,Muted);Text(605,505,State>=2?TEXT("报警中"):TEXT("监测中"),18,State>=2?Alert:Ivory);
            const int32 Action=!Running?400:Owner->CanFinishSafety()?401:402;
            const FString ActionText=!Running?TEXT("启动演练"):Owner->CanFinishSafety()?TEXT("结束演练"):TEXT("中止演练");
            Rect(300,585,260,56,Hover==Action?Gold:Muted);CenterText(FSlateRect(300,585,560,641),ActionText,18,Ivory);
            if(State>=2)Text(300,711,TEXT("查看疏散路线  →"),18,Hover==403?Gold:Ivory);
            if(!Running&&!Owner->GetLastEvacuationResult().IsEmpty())Text(300,675,Owner->GetLastEvacuationResult(),15,Muted);
            if(State>=2){
            Box(1000,260,508,460,FLinearColor(.012f,.016f,.020f,.94f));
            Text(1032,291,TEXT("人员清点"),25,Ivory,true);
            Text(1032,365,TEXT("你的状态"),14,Muted);
            Text(1032,398,Owner->HasPlayerGathered()?TEXT("已到室外集合点"):TEXT("尚未集合"),17,Owner->HasPlayerGathered()?Safe:Ivory);
            Text(1032,449,TEXT("住户状态"),14,Muted);
            Text(1032,482,Owner->GetResidentEvacuationStatus(),17,Owner->HasResidentGathered()?Safe:Ivory);
            Text(1032,545,FString::Printf(TEXT("报警后用时    %.1f 秒"),Owner->GetAlarmElapsed()),17,Gold);
            }
            if(!Owner->IsSafetyReady())Text(300,773,TEXT("演练暂不可用"),14,Alert);
        }
        else if(Mode==9&&Owner->GetComfortPage()==3)
        {
            Text(56,205,TEXT("昼夜时间"),21,Hover==640?Ivory:Muted);
            Text(56,257,TEXT("自然通风"),21,Hover==641?Ivory:Muted);
            Text(56,309,TEXT("天气"),21,Hover==642?Ivory:Muted);
            Text(56,361,TEXT("室内环境"),21,Ivory);Box(48,357,3,29,Gold);
            Text(324,133,TEXT("室内环境"),34,Ivory,true);
            Text(1300,152,Owner->IsSafetyDrillRunning()?TEXT("模拟估算 · 演练暂停"):TEXT("模拟估算"),16,Muted);
            const TCHAR* MetricLabels[]={TEXT("温度"),TEXT("相对湿度"),TEXT("PM2.5")};
            const TCHAR* Units[]={TEXT("°C"),TEXT("%"),TEXT("µg/m³")};
            auto MetricValue=[](const CourseworkIndoor::FReading& R,int32 Metric)
            {
                return Metric==0?R.Temperature:Metric==1?R.RelativeHumidity:R.PM25;
            };
            auto ValueText=[&](const CourseworkIndoor::FReading& R,int32 Metric)
            {
                const double Value=MetricValue(R,Metric);
                return Metric==0?FString::Printf(TEXT("%.1f %s"),Value,Units[Metric])
                    :FString::Printf(TEXT("%.0f %s"),Value,Units[Metric]);
            };
            auto Filter=[&](FSlateRect R,const TCHAR* Label,int32 Action,bool Selected)
            {
                Rect(R.Left,R.Top,R.Right-R.Left,R.Bottom-R.Top,Selected||Hover==Action?Gold:Muted);
                CenterText(R,Label,16,Selected?Ivory:Muted);
            };
            for(int32 I=0;I<2;++I)
                Filter(FSlateRect(324+105*I,227,422+105*I,274),I?TEXT("二楼"):TEXT("一楼"),880+I,EnvironmentFloor==I);
            for(int32 I=0;I<3;++I)
                Filter(FSlateRect(612+130*I,227,732+130*I,274),MetricLabels[I],882+I,EnvironmentMetric==I);
            const double Low[]={18.,35.,0.},High[]={33.,90.,65.};
            const FLinearColor Cool(.17f,.40f,.48f),Middle(.27f,.35f,.36f),Warm(.63f,.36f,.20f);
            auto Shade=[&](double Value)
            {
                const double Ratio=FMath::Clamp((Value-Low[EnvironmentMetric])/(High[EnvironmentMetric]-Low[EnvironmentMetric]),0.,1.);
                return Ratio<.5?FMath::Lerp(Cool,Middle,Ratio*2.):FMath::Lerp(Middle,Warm,(Ratio-.5)*2.);
            };
            static const TArray<TArray<FVector2D>> ZoneTriangles=[]
            {
                TArray<TArray<FVector2D>> Result;
                for(const auto& Zone:EnvironmentZones)
                {
                    TArray<FVector2D> Outline;
                    for(const auto World:Zone.Outline)Outline.Add(EnvironmentPoint(World));
                    TArray<FVector2D>& Triangles=Result.AddDefaulted_GetRef();
                    if(!FGeomTools2D::TriangulatePoly(Triangles,Outline))
                    {
                        Algo::Reverse(Outline);
                        Triangles.Reset();
                        FGeomTools2D::TriangulatePoly(Triangles,Outline);
                    }
                }
                return Result;
            }();
            Box(325,342,663,328,FLinearColor(.052f,.064f,.069f));
            for(int32 I=0;I<UE_ARRAY_COUNT(EnvironmentZones);++I)
            {
                const auto& Zone=EnvironmentZones[I];
                if(Zone.Floor!=EnvironmentFloor||ZoneTriangles[I].IsEmpty())continue;
                FLinearColor Color=Shade(MetricValue(Owner->GetIndoorEnvironment(Zone.Room),EnvironmentMetric));
                if(Zone.Room!=Room&&Hover==110+Zone.Room)Color=FMath::Lerp(Color,Ivory,.10f);
                TArray<FSlateVertex> Vertices;
                TArray<SlateIndex> Indices;
                Vertices.Reserve(ZoneTriangles[I].Num());
                Indices.Reserve(ZoneTriangles[I].Num());
                const FColor Fill=Color.ToFColor(true);
                for(const auto P:ZoneTriangles[I])
                {
                    Indices.Add(Vertices.Num());
                    Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(
                        G.GetAccumulatedRenderTransform(),FVector2f(O+P*S),FVector2f(.5f,.5f),Fill));
                }
                FSlateDrawElement::MakeCustomVerts(Out,Layer+1,FSlateApplication::Get().GetRenderer()->GetResourceHandle(*White),
                    Vertices,Indices,nullptr,0,0);
            }
            for(const auto& Wall:MapWalls)if(int32(Wall[0])==EnvironmentFloor)
                Line({EnvironmentPoint({Wall[1],Wall[2]}),EnvironmentPoint({Wall[3],Wall[4]})},Ink,2);
            for(const auto& Zone:EnvironmentZones)if(Zone.Floor==EnvironmentFloor)
            {
                if(Zone.Room==Room)
                {
                    TArray<FVector2D> Border;
                    for(const auto P:Zone.Outline)Border.Add(EnvironmentPoint(P));
                    Border.Add(EnvironmentPoint(Zone.Outline[0]));
                    Line(MoveTemp(Border),Gold,1.5f);
                }
                const auto Label=EnvironmentPoint(Zone.Label);
                CenterText(FSlateRect(Label.X-55,Label.Y-14,Label.X+55,Label.Y+14),
                    Zone.Room==8?TEXT("走廊楼梯"):CourseworkRooms::Get(Zone.Room).Name,16,Ivory);
            }
            for(int32 I=0;I<28;++I)
                Box(325+8*I,708,8,7,Shade(FMath::Lerp(Low[EnvironmentMetric],High[EnvironmentMetric],I/27.)));
            Text(325,725,FString::Printf(TEXT("%.0f %s"),Low[EnvironmentMetric],Units[EnvironmentMetric]),14,Muted);
            Text(498,725,FString::Printf(TEXT("%.0f %s"),High[EnvironmentMetric],Units[EnvironmentMetric]),14,Muted);
            const auto Indoor=Owner->GetIndoorEnvironment(Room),Outdoor=Owner->GetOutdoorEnvironment();
            Text(1045,322,CourseworkRooms::Get(Room).Name,27,Ivory);
            Text(1320,332,Owner->GetWeatherName(),17,Muted);
            Text(1250,390,TEXT("室内"),16,Ivory);Text(1372,390,TEXT("室外"),16,Muted);
            for(int32 I=0;I<3;++I)
            {
                const float Y=434+48*I;
                Text(1045,Y,MetricLabels[I],17,EnvironmentMetric==I?Gold:Muted);
                Text(1250,Y,ValueText(Indoor,I),18,Ivory);
                Text(1372,Y,ValueText(Outdoor,I),18,Muted);
            }
            Line({{1045,580},{1455,580}},FLinearColor(.4f,.42f,.44f,.36f));
            const int32 Windows=Owner->GetRoomWindowCount(Room);
            if(Windows>0&&!Owner->IsSafetyDrillRunning())
            {
                Filter(FSlateRect(1045,612,1240,664),TEXT("打开窗户"),650,false);
                Filter(FSlateRect(1260,612,1455,664),TEXT("关闭窗户"),651,false);
            }
            if(Windows>0)
                Text(1045,690,FString::Printf(TEXT("已开 %d / %d 扇窗"),Owner->GetRoomOpenWindowCount(Room),Windows),16,Muted);
            else
                Text(1045,690,TEXT("该区域无直接外窗"),16,Muted);
        }
        else if(Mode==9&&Owner->GetComfortPage()==1)
        {
            Text(56,205,TEXT("昼夜时间"),21,Hover==640?Ivory:Muted);
            Text(56,257,TEXT("自然通风"),21,Ivory);Box(48,253,3,29,Gold);Text(56,309,TEXT("天气"),21,Hover==642?Ivory:Muted);
            Text(56,361,TEXT("室内环境"),21,Hover==643?Ivory:Muted);
            for(int32 I=0;I<CourseworkRooms::Count;++I){const int32 ID=CourseworkRooms::DisplayOrder[I];const float Y=405+41.f*I;const bool Selected=Room==ID;if(Selected)Box(52,Y,194,39,Ivory);else if(Hover==110+ID)Box(52,Y,194,39,FLinearColor(1,1,1,.045f));const auto& R=CourseworkRooms::Get(ID);Text(68,Y+3,R.Name,16,Selected?Ink:Muted);Text(68,Y+24,R.Floor,11,Selected?Ink:Muted);}
            const auto& R=CourseworkRooms::Get(Room);const int32 Count=Owner->GetRoomWindowCount(Room),Opened=Owner->GetRoomOpenWindowCount(Room);const bool Locked=Owner->IsSafetyDrillRunning(),Cross=Owner->HasRoomCrossFlow(Room);const float Strength=Owner->GetRoomVentilation(Room);
            Text(300,197,R.Name,34,Ivory,true);
            Text(300,338,Locked?TEXT("演练优先"):Cross?TEXT("对流通风"):Opened?TEXT("局部换气"):Strength>.03f?TEXT("间接换气"):TEXT("尚未开窗"),34,Ivory,true);
            Box(300,424,540,4,FLinearColor(.2f,.22f,.23f));Box(300,424,540*Strength,4,Gold);
            Text(300,446,TEXT("弱"),13,Muted);Text(550,446,TEXT("一般"),13,Muted);Text(812,446,TEXT("较好"),13,Muted);
            Text(300,498,Count?FString::Printf(TEXT("本房已开  %d / %d 扇窗"),Opened,Count):TEXT("本房没有直接外窗"),20,Count?Ivory:Muted);
            const FLinearColor ActionColor=Count&&!Locked?Ivory:Muted;
            for(int32 I=0;I<2;++I){const float X=300+266.f*I;const bool Selected=Count&&(I==0?Opened==Count:Opened==0);Rect(X,552,250,56,!Locked&&Count&&(Selected||Hover==650+I)?Gold:Muted);CenterText(FSlateRect(X,552,X+250,608),I?TEXT("关闭窗户"):TEXT("打开窗户"),18,ActionColor);}
            if(Count)Text(300,700,TEXT("到窗边查看  →"),17,!Locked&&Hover==654?Gold:Locked?Muted:Ivory);
            CenterText(FSlateRect(1300,119,1516,169),TEXT("全部关窗"),16,!Locked&&Hover==653?Gold:Muted);
            Text(1050,310,TEXT("室外风向"),18,Muted);Text(1050,360,TEXT("东  →  西"),30,Ivory);
            Rect(1050,552,330,56,Hover==652?Gold:Muted);CenterText(FSlateRect(1050,552,1380,608),Owner->IsAirflowDisplayed()?TEXT("隐藏气流"):TEXT("显示气流"),18,Locked?Muted:Ivory);

        }
        else if(Mode==9&&Owner->GetComfortPage()==2)
        {
            Text(56,205,TEXT("昼夜时间"),21,Hover==640?Ivory:Muted);Text(56,257,TEXT("自然通风"),21,Hover==641?Ivory:Muted);Text(56,309,TEXT("天气"),21,Ivory);Box(48,305,3,29,Gold);
            Text(56,361,TEXT("室内环境"),21,Hover==643?Ivory:Muted);
            const bool Locked=Owner->IsSafetyDrillRunning(),Auto=Owner->IsAutomaticWeather();
            Text(300,197,TEXT("天气"),34,Ivory,true);
            Rect(1300,119,216,50,!Locked&&(Auto||Hover==860)?Gold:Muted);CenterText(FSlateRect(1300,119,1516,169),Auto?TEXT("自动变化  ✓"):TEXT("自动变化"),17,Locked?Muted:Auto?Gold:Ivory);
            Text(300,338,Owner->GetWeatherName(),34,Ivory,true);
            if(Owner->GetWeatherTransition()<1){Box(300,469,520,3,Muted);Box(300,469,520*Owner->GetWeatherTransition(),3,Gold);}
            const TCHAR* Names[]={TEXT("晴"),TEXT("多云"),TEXT("阴天"),TEXT("雨天")};
            for(int32 I=0;I<4;++I){const float X=300+260.f*I;const bool Selected=Owner->GetWeatherKind()==I;Rect(X,560,240,72,!Locked&&(Selected||Hover==861+I)?Gold:Muted);if(Selected)Box(X+1,561,238,70,FLinearColor(Gold.R,Gold.G,Gold.B,.08f));CenterText(FSlateRect(X,560,X+240,632),Names[I],22,Locked?Muted:Ivory);}
            if(Locked)Text(300,700,TEXT("演练中"),17,Gold);else if(Auto&&!Owner->IsTimeFlowing())Text(300,700,TEXT("自动天气随时间固定"),17,Muted);
            const float Cloud=Owner->GetWeatherCloudCover();
            auto Circle=[&](FVector2D C,float R,FLinearColor Color){TArray<FVector2D> P;for(int32 I=0;I<=48;++I){const float A=I*2*PI/48;P.Add(C+FVector2D(FMath::Cos(A),FMath::Sin(A))*R);}Line(P,Color,2);};
            Circle({1225,340},50,FLinearColor(Gold.R,Gold.G,Gold.B,1-Cloud*.7f));
            if(Cloud>.15f)
            {
                TArray<FVector2D> P;
                auto Curve=[&](FVector2D A,FVector2D B,FVector2D C,FVector2D D){for(int32 I=0;I<=20;++I){const float T=I/20.f,U=1-T;P.Add(A*(U*U*U)+B*(3*U*U*T)+C*(3*U*T*T)+D*(T*T*T));}};
                Curve({1185,425},{1140,425},{1140,361},{1190,361});Curve({1190,361},{1192,283},{1308,283},{1308,365});Curve({1308,365},{1370,348},{1384,425},{1325,425});Line(P,Muted,2);Line({{1325,425},{1185,425}},Muted,2);
            }
            else for(int32 I=0;I<8;++I){const float A=I*PI/4;const FVector2D D(FMath::Cos(A),FMath::Sin(A));Line({FVector2D(1225,340)+D*66,FVector2D(1225,340)+D*79},Gold,2);}
            if(Owner->GetWeatherKind()==3)for(int32 I=0;I<5;++I){const float X=1195+I*30;Line({{X,445},{X-8,464}},Muted,2);}
        }
        else if(Mode==9)
        {
            SyncTimeDraft();const bool Locked=Owner->IsSafetyDrillRunning();
            Text(56,205,TEXT("昼夜时间"),21,Ivory);Box(48,201,3,29,Gold);Text(56,257,TEXT("自然通风"),21,Hover==641?Ivory:Muted);Text(56,309,TEXT("天气"),21,Hover==642?Ivory:Muted);
            Text(56,361,TEXT("室内环境"),21,Hover==643?Ivory:Muted);
            Text(300,197,TEXT("昼夜"),34,Ivory,true);
            const int32 Current=FMath::FloorToInt(Owner->GetDaylightHour()*60+.0001f)%1440;
            Text(300,300,FString::Printf(TEXT("当前 %02d:%02d"),Current/60,Current%60),19,Muted);
            Text(300,412,TEXT("一天用时"),17,Muted);
            const float Speeds[]={6,24,60};for(int32 I=0;I<3;++I){const float X=300+128.f*I;const bool Selected=FMath::IsNearlyEqual(DraftMinutes,Speeds[I]);if(Selected)Box(X,453,120,48,FLinearColor(Gold.R,Gold.G,Gold.B,.1f));Rect(X,453,120,48,!Locked&&(Selected||Hover==630+I)?Gold:Muted);CenterText(FSlateRect(X,453,X+120,501),FString::Printf(TEXT("%.0f 分钟"),Speeds[I]),16,Locked?Muted:Selected?Ivory:Muted);}
            Text(300,696,TEXT("窗边查看  →"),17,!Locked&&Hover==621?Gold:Locked?Muted:Ivory);
            const FVector2D C(930,440);const float Radius=220;
            auto FacePoint=[&](float Hour,float R){const float A=Hour*2*PI/24+PI/2;return C+FVector2D(FMath::Cos(A),FMath::Sin(A))*R;};
            auto CircleLine=[&](FVector2D Center,float R,FLinearColor Color,float Thickness){TArray<FVector2D> P;for(int32 I=0;I<=128;++I){const float A=I*2*PI/128;P.Add(Center+FVector2D(FMath::Cos(A),FMath::Sin(A))*R);}Line(P,Color,Thickness);};
            CircleLine(C,Radius+12,FLinearColor(.55f,.53f,.46f,.32f),1);
            CircleLine(C,Radius-28,FLinearColor(.55f,.53f,.46f,.22f),1);
            for(int32 I=0;I<96;++I){const float H=I/4.f;const bool Major=I%4==0;const bool Day=H>=6&&H<=18;Line({FacePoint(H,Radius-(Major?13:5)),FacePoint(H,Radius)},Day?FLinearColor(.82f,.73f,.53f,.8f):FLinearColor(.49f,.58f,.69f,.65f),Major?1.5f:1.f);}
            for(int32 H=0;H<24;H+=3){const FVector2D P=FacePoint(float(H),Radius+39);CenterText(FSlateRect(P.X-24,P.Y-15,P.X+24,P.Y+15),FString::Printf(TEXT("%02d"),H),16,Muted);}
            const FVector2D Tip=FacePoint(DraftHour,Radius-4);
            Line({FacePoint(DraftHour,100),FacePoint(DraftHour,Radius-23)},Locked?Muted:Gold,2);
            CircleLine(Tip,9,Locked?Muted:Gold,2);
            // The face centre remains open around the digital readout.
            const int32 M=FMath::RoundToInt(DraftHour*60)%1440;
            const FString Time=FString::Printf(TEXT("%02d:%02d"),M/60,M%60);
            const float TW=Measure->Measure(Time,FontFor(54,false,true)).X;Text(C.X-TW/2,384,Time,54,Ivory,false,true);
            Rect(785,738,22,22,Locked?Muted:Gold);if(DraftFixed)Line({{789,748},{796,755},{805,742}},Gold,2);
            Text(824,734,TEXT("固定时间"),19,Locked?Muted:Ivory);
            const bool Changed=FMath::Abs(DraftHour-Owner->GetDaylightHour())>.001f||DraftFixed==Owner->IsTimeFlowing()||!FMath::IsNearlyEqual(DraftMinutes,Owner->GetTimeDayMinutes());
            Rect(1250,725,210,52,Locked||!Changed?Muted:Gold);CenterText(FSlateRect(1250,725,1460,777),TEXT("应用"),19,Locked||!Changed?Muted:Ivory);
            if(Locked)Text(300,360,TEXT("演练中"),17,Gold);
        }
        else if(Mode==1)
        {
            Text(56,154,TEXT("参观"),17,Muted);Text(56,205,TEXT("地点导航"),21,Ivory);
            Text(300,160,TEXT("自由探索  /  住宅"),14,Muted);Text(300,197,TEXT("参观导航"),34,Ivory,true);
            const TCHAR* Destinations[]={TEXT("房屋外观"),TEXT("客厅"),TEXT("厨房"),TEXT("二楼走廊"),TEXT("回到入口"),TEXT("操作帮助")};
            for(int32 I=0;I<6;++I){const float Y=288+64.f*I;if(Hover==300+I)Box(296,Y,390,59,FLinearColor(1,1,1,.08f));Text(302,Y+15,FString::Printf(TEXT("%02d"),I+1),16,Gold,false,true);Text(348,Y+12,Destinations[I],21,Ivory);Text(658,Y+13,TEXT("›"),23,Muted,false,true);Line({{300,Y+60},{682,Y+60}},FLinearColor(.4f,.4f,.4f,.14f));}
            Text(300,713,TEXT("选择地点前往，或关闭面板继续参观"),13,Muted);
        }
        else if(Mode==4)
        {
            Text(300,197,TEXT("操作设置"),34,Ivory,true);
            Text(300,295,TEXT("鼠标灵敏度"),19,Ivory);Text(601,295,FString::Printf(TEXT("%.2f ×"),Owner->GetSensitivity()),18,Gold,false,true);Slider(353,(Owner->GetSensitivity()-.25f)/1.75f,true);Text(300,379,TEXT("0.25 ×"),13,Muted,false,true);Text(653,379,TEXT("2 ×"),13,Muted,false,true);
            Text(300,466,TEXT("移动速度"),19,Ivory);Text(601,466,FString::Printf(TEXT("%.2f ×"),Owner->GetSpeedScale()),18,Gold,false,true);Slider(524,(Owner->GetSpeedScale()-.5f)/1.5f,true);Text(300,550,TEXT("0.5 ×"),13,Muted,false,true);Text(653,550,TEXT("2 ×"),13,Muted,false,true);
            Rect(300,640,180,52,Hover==216?Gold:Muted);CenterText(FSlateRect(300,640,480,692),TEXT("恢复默认"),17,Ivory);
            CenterText(FSlateRect(520,640,730,692),TEXT("操作帮助  →"),17,Hover==305?Gold:Ivory);

        }
        Box(0,824,1600,76,FLinearColor(0,0,0,.26f));Line({{0,824},{1600,824}},FLinearColor(.5f,.5f,.48f,.25f));
        const float RightWidth=54+16+Measure->Measure(TEXT("返回"),FontFor(17)).X;
        KeyHint(1544-RightWidth,TEXT("Esc"),TEXT("返回"));
        return Layer+4;
    }
private:
    TWeakObjectPtr<ACourseworkHUD> Owner;
    int32 Hover=INDEX_NONE,Drag=INDEX_NONE;
    int32 EnvironmentFloor=0, EnvironmentMetric=0;
    int32 EnvironmentRoom[2]={0,1};
    mutable int32 DraftRevision=INDEX_NONE;
    mutable float DraftHour=12;
    mutable float DraftMinutes=24;
    mutable bool DraftFixed=false;
    int32 Typography=4;
    bool bDetail=false;
    bool bBodyDetail=false;
    int32 BodyTypography=0;
};

TSharedRef<SWidget> UCourseworkControlWidget::RebuildWidget(){Menu=SNew(SCourseworkControl);Menu->Configure(Owner);return Menu.ToSharedRef();}
void UCourseworkControlWidget::Configure(ACourseworkHUD* HUD){Owner=HUD;if(Menu)Menu->Configure(HUD);}
void UCourseworkControlWidget::SelectRoom(int32 Room){if(Menu){Menu->Room=CourseworkRooms::Clamp(Room);Menu->Invalidate(EInvalidateWidgetReason::Paint);}}
int32 UCourseworkControlWidget::GetRoom()const{return Menu?Menu->Room:0;}
bool UCourseworkControlWidget::ExercisePointer(FVector2D P)
{
    if(!Menu)return false;
    const FGeometry G=Menu->GetCachedGeometry();if(G.GetLocalSize().X<1)return false;
    const FVector2D Absolute=G.LocalToAbsolute(Menu->Origin(G)+P*Menu->Scale(G));
    const TSet<FKey> Pressed={EKeys::LeftMouseButton},Released;
    const FPointerEvent Down(0,Absolute,Absolute,Pressed,EKeys::LeftMouseButton,0,FModifierKeysState());
    const FPointerEvent Up(0,Absolute,Absolute,Released,EKeys::LeftMouseButton,0,FModifierKeysState());
    const bool Hit=Menu->Hit(P)>=0;
    UE_LOG(LogTemp,Display,TEXT("CONTROL_POINTER mode=%d room=%d geometry=%s input=%s mapped=%s hit=%d before=%.4f"),Owner?Owner->GetPanel():-1,Menu->Room,*G.GetLocalSize().ToString(),*P.ToString(),*Menu->DesignPoint(G,Absolute).ToString(),Menu->Hit(P),Owner?Owner->GetRoomBrightness(Menu->Room):0);
    Menu->OnMouseButtonDown(G,Down);Menu->OnMouseButtonUp(G,Up);
    UE_LOG(LogTemp,Display,TEXT("CONTROL_POINTER after=%.4f"),Owner?Owner->GetRoomBrightness(Menu->Room):0);
    return Hit;
}
void UCourseworkControlWidget::ReleaseSlateResources(bool Children){Super::ReleaseSlateResources(Children);Menu.Reset();}

bool UCourseworkControlWidget::ExerciseDrag(FVector2D P,int32 Phase)
{
    if(!Menu)return false;const FGeometry G=Menu->GetCachedGeometry();if(G.GetLocalSize().X<1)return false;
    const FVector2D Absolute=G.LocalToAbsolute(Menu->Origin(G)+P*Menu->Scale(G));
    TSet<FKey> Keys;if(Phase!=2)Keys.Add(EKeys::LeftMouseButton);
    const FPointerEvent E(0,Absolute,Absolute,Keys,Phase==1?FKey():EKeys::LeftMouseButton,0,FModifierKeysState());
    if(Phase==0)return Menu->OnMouseButtonDown(G,E).IsEventHandled();
    if(Phase==1)return Menu->OnMouseMove(G,E).IsEventHandled();
    return Menu->OnMouseButtonUp(G,E).IsEventHandled();
}
