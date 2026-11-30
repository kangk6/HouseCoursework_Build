#include "CourseworkDaylight.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/PostProcessVolume.h"
#include "EngineUtils.h"
#include "EngineGlobals.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "Components/LightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "HAL/IConsoleManager.h"
#include "CourseworkClock.h"

ACourseworkDaylight::ACourseworkDaylight()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.bStartWithTickEnabled=false;
    // Explicit cooked references; original mesh assets remain unchanged.
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh0(TEXT("/Game/Coursework/Daylight/SM_Window_Floor1_A3_400_Daylight.SM_Window_Floor1_A3_400_Daylight"));
    if(Mesh0.Object)ComparisonMeshes.Add(Mesh0.Object);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh1(TEXT("/Game/Coursework/Daylight/SM_Curtains_A1_Daylight.SM_Curtains_A1_Daylight"));
    if(Mesh1.Object)ComparisonMeshes.Add(Mesh1.Object);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh2(TEXT("/Game/Coursework/Daylight/SM_Curtains_A2_Daylight.SM_Curtains_A2_Daylight"));
    if(Mesh2.Object)ComparisonMeshes.Add(Mesh2.Object);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh3(TEXT("/Game/Coursework/Daylight/SM_Curtains_A3_Daylight.SM_Curtains_A3_Daylight"));
    if(Mesh3.Object)ComparisonMeshes.Add(Mesh3.Object);
    auto* Root=CreateDefaultSubobject<USceneComponent>(TEXT("EnvironmentRoot"));SetRootComponent(Root);
    BackgroundGround=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("DistantGround"));BackgroundGround->SetupAttachment(Root);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> GroundMesh(TEXT("/Engine/BasicShapes/Plane.Plane"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> GroundMaterial(TEXT("/Game/HouseFurniture/Materials/Generic/MI_Grass_A.MI_Grass_A"));
    BackgroundGround->bVisibleInRealTimeSkyCaptures=false;BackgroundGround->bVisibleInReflectionCaptures=false;
    BackgroundGround->bAffectDistanceFieldLighting=false;BackgroundGround->bAffectDynamicIndirectLighting=false;
    BackgroundGround->SetStaticMesh(GroundMesh.Object);BackgroundGround->SetMaterial(0,GroundMaterial.Object);
    BackgroundGround->SetRelativeLocation(FVector(-2000,5000,-26));BackgroundGround->SetRelativeScale3D(FVector(20000,20000,1));
    BackgroundGround->SetCollisionEnabled(ECollisionEnabled::NoCollision);BackgroundGround->SetCanEverAffectNavigation(false);BackgroundGround->SetCastShadow(false);BackgroundGround->SetVisibility(false);
    Sun=CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("ComparisonSun"));Sun->SetupAttachment(Root);
    Sun->SetMobility(EComponentMobility::Movable);Sun->SetVisibility(false);
    Sun->DynamicShadowDistanceMovableLight=6000;Sun->DynamicShadowCascades=4;Sun->ShadowBias=.35f;
    Sun->bAtmosphereSunLight=true;Sun->AtmosphereSunLightIndex=0;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Celestial(TEXT("/Game/Coursework/Celestial/M_CelestialSky.M_CelestialSky"));
    CelestialMaterial=Celestial.Object;
    if(CelestialMaterial)Sun->AtmosphereSunDiskColorScale=FLinearColor::Black;
    Moon=CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("Moonlight"));Moon->SetupAttachment(Root);
    Moon->SetMobility(EComponentMobility::Movable);Moon->SetVisibility(false);Moon->SetIntensity(0);
    Moon->DynamicShadowDistanceMovableLight=6000;Moon->DynamicShadowCascades=3;Moon->ShadowBias=.35f;
    Moon->SetLightSourceAngle(1.3f);Moon->bAtmosphereSunLight=false;
    Atmosphere=CreateDefaultSubobject<USkyAtmosphereComponent>(TEXT("ComparisonAtmosphere"));Atmosphere->SetupAttachment(Root);Atmosphere->SetVisibility(false);
    Sky=CreateDefaultSubobject<USkyLightComponent>(TEXT("ComparisonSky"));Sky->SetupAttachment(Root);
    Sky->SetMobility(EComponentMobility::Movable);Sky->SourceType=SLS_CapturedScene;Sky->bRealTimeCapture=true;Sky->bLowerHemisphereIsBlack=true;Sky->CubemapResolution=64;Sky->SetVisibility(false);
}
bool ACourseworkDaylight::Apply(float Value)
{
    if(!FMath::IsFinite(Value))return false;
    if(!bActive)
    {
        if(!Cast<UMaterialInstanceDynamic>(BackgroundGround->GetMaterial(0)))if(auto* GroundMID=BackgroundGround->CreateDynamicMaterialInstance(0))
        {GroundMID->SetScalarParameterValue(TEXT("Tile_U"),2000);GroundMID->SetScalarParameterValue(TEXT("Tile_V"),2000);}
        Actors.Empty();Components.Empty();Meshes.Empty();OriginalMeshReferences.Empty();SkyParameters.Empty();WeatherSkies.Empty();
        for(TActorIterator<AActor> It(GetWorld());It;++It)
        {
            if(*It==this)continue;
            const FString Class=It->GetClass()->GetName();
            const bool Environment=Class.Contains(TEXT("Sky"))||Class==TEXT("DirectionalLight")||Class.Contains(TEXT("HeightFog"))||Class.Contains(TEXT("SkyAtmosphere"))||It->GetName().StartsWith(TEXT("CourseworkNightAmbient_"));
            if(!Environment)continue;
            Actors.Add({*It,It->IsHidden(),It->IsActorTickEnabled()});It->SetActorTickEnabled(false);
            const bool NightAmbient=It->GetName().StartsWith(TEXT("CourseworkNightAmbient_"));
            if(!NightAmbient)It->SetActorHiddenInGame(true);
            TArray<USceneComponent*> Parts;It->GetComponents(Parts);
            for(auto* C:Parts)
            {
                auto* Ambient=Cast<ULightComponent>(C);
                auto* Fog=Cast<UExponentialHeightFogComponent>(C);auto* Directional=Cast<UDirectionalLightComponent>(C);
                Components.Add({C,C->IsVisible(),Ambient?Ambient->Intensity:-1.f,Fog?Fog->FogDensity:-1.f,Fog?Fog->SecondFogData.FogDensity:-1.f,Directional&&Directional->bAtmosphereSunLight,Fog?Fog->FogMaxOpacity:-1.f});
                if(Directional)Directional->SetAtmosphereSunLight(false);
                if(Class.Contains(TEXT("Sky")))if(auto* Mesh=Cast<UStaticMeshComponent>(C))for(int32 Slot=0;Slot<Mesh->GetNumMaterials();++Slot)if(auto* MID=Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(Slot)))
                {
                    FSkyParameters State;State.Material=MID;TArray<FMaterialParameterInfo> Infos;TArray<FGuid> IDs;MID->GetAllVectorParameterInfo(Infos,IDs);
                    for(const auto& Info:Infos){FLinearColor Color;if(Info.Name.ToString().Contains(TEXT("color"))&&MID->GetVectorParameterValue(Info,Color))State.Colors.Add({Info.Name,Color});}
                    Infos.Empty();IDs.Empty();MID->GetAllScalarParameterInfo(Infos,IDs);
                    for(const auto& Info:Infos){float ParameterValue=0;if(Info.Name.ToString().Contains(TEXT("brightness"))&&MID->GetScalarParameterValue(Info,ParameterValue))State.Brightness.Add({Info.Name,ParameterValue});}
                    SkyParameters.Add(MoveTemp(State));
                    FWeatherSky W;W.Mesh=Mesh;W.Slot=Slot;W.Original=MID;OriginalMeshReferences.Emplace(MID);W.Colors=SkyParameters.Last().Colors;W.Brightness=SkyParameters.Last().Brightness;
                    W.Direction=MID->K2_GetVectorParameterValue(TEXT("Light direction"));
                    auto* WeatherMID=UMaterialInstanceDynamic::Create(CelestialMaterial?CelestialMaterial.Get():MID->Parent.Get(),Mesh);WeatherMID->CopyParameterOverrides(MID);Mesh->SetMaterial(Slot,WeatherMID);W.Material=WeatherMID;WeatherSkies.Add(MoveTemp(W));
                }
                if(!Ambient)C->SetVisibility(false,false);
            }
        }
        for(TActorIterator<AActor> It(GetWorld());It;++It)
        {TArray<UStaticMeshComponent*> Parts;It->GetComponents(Parts);for(auto* C:Parts)if(C->Mobility!=EComponentMobility::Static)if(UStaticMesh* Original=C->GetStaticMesh())
        {for(const auto& Comparison:ComparisonMeshes)if(Comparison->GetName()==Original->GetName()+TEXT("_Daylight"))
        {if(C->SetStaticMesh(Comparison)){Meshes.Add({C,Original});OriginalMeshReferences.Emplace(Original);}break;}}}
        // Keep the authored night metering envelope through the daytime blend.
        // Fixing day exposure at 1 while night adapts down to .15 made the same
        // electric lights much darker as soon as daytime weather lost direct sun.
        float ExposureMin=.15f,ExposureMax=5.f,ExposureBias=0,Priority=-FLT_MAX;
        EAutoExposureMethod ExposureMethod=AEM_Histogram;
        for(TActorIterator<APostProcessVolume> It(GetWorld());It;++It)if(It->bUnbound&&It->BlendWeight>0&&It->Priority>Priority)
        {Priority=It->Priority;ExposureMin=It->Settings.AutoExposureMinBrightness;ExposureMax=It->Settings.AutoExposureMaxBrightness;ExposureBias=It->Settings.AutoExposureBias;ExposureMethod=It->Settings.AutoExposureMethod;}
        Exposure=GetWorld()->SpawnActor<APostProcessVolume>();Exposure->bUnbound=true;Exposure->Priority=100;Exposure->BlendWeight=0;
        auto& P=Exposure->Settings;P.bOverride_AutoExposureMinBrightness=true;P.bOverride_AutoExposureMaxBrightness=true;
        P.AutoExposureMinBrightness=ExposureMin;P.AutoExposureMaxBrightness=ExposureMax;
        P.bOverride_AutoExposureBias=true;P.AutoExposureBias=ExposureBias;
        P.bOverride_AutoExposureMethod=true;P.AutoExposureMethod=ExposureMethod;
        // Lens effects must not depend on the daylight/exposure blend: otherwise
        // the legacy night volume reintroduces colored flare ghosts at sunset.
        // Keep lens presentation and neutral white balance independent of time.
        // The authored night grade (4757K + reduced red) cooled even noon rooms.
        // Neutral grading preserves warm bulbs and naturally cool outdoor sky.
        LensEffects=GetWorld()->SpawnActor<APostProcessVolume>();LensEffects->bUnbound=true;LensEffects->Priority=200;LensEffects->BlendWeight=0;
        auto& Lens=LensEffects->Settings;
        Lens.bOverride_LensFlareIntensity=true;Lens.LensFlareIntensity=0;
        Lens.bOverride_BloomIntensity=true;Lens.BloomIntensity=.45f;
        Lens.bOverride_BloomThreshold=true;Lens.BloomThreshold=1.f;
        Lens.bOverride_WhiteTemp=true;Lens.WhiteTemp=6500.f;
        Lens.bOverride_WhiteTint=true;Lens.WhiteTint=0;
        Lens.bOverride_SceneColorTint=true;Lens.SceneColorTint=FLinearColor::White;
        // Let the movable sky replace the legacy static sky before enabling
        // atmosphere; no baked atmosphere dependency is introduced.
        // A 64px sky-only GPU capture is cheap enough to update every frame.
        // Keep irradiance and reflections on the same clock as the moving sun.
        if(auto* CVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkyLight.RealTimeReflectionCapture.TimeSlice")))
        {OriginalSkyTimeSlice=CVar->GetInt();bChangedSkyTimeSlice=OriginalSkyTimeSlice!=0;if(bChangedSkyTimeSlice)CVar->SetWithCurrentPriority(0);}
        bActive=true;RenderedHour=float(FCourseworkClock::Wrap(Value));PreviewWeight=0;
        AtmosphereFenceFrame=GFrameCounter+1;bAtmosphereFenceStarted=false;
        Sky->SetVisibility(true);Sun->SetVisibility(true);SetActorTickEnabled(true);
    }
    Hour=float(FCourseworkClock::Wrap(Value));
    Elevation=FMath::Max(0.f,65.f*FMath::Sin((Hour-6)/12.f*PI));
    if(PreviewWeight==0)UpdateLighting();
    return true;
}
bool ACourseworkDaylight::Snap(float Value)
{
    if(!Apply(Value))return false;
    RenderedHour=Hour;PreviewWeight=1;UpdateLighting();return true;
}
void ACourseworkDaylight::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);if(!bActive)return;
    // Shortest circular distance: 23:59 -> 00:00 must not sweep through noon.
    float Delta=Hour-RenderedHour;
    if(Delta>12)Delta-=24;
    if(Delta< -12)Delta+=24;
    const float Step=Delta*(1-FMath::Exp(-DeltaSeconds/.12f));
    RenderedHour=float(FCourseworkClock::Wrap(RenderedHour+FMath::Clamp(Step,-10.f*DeltaSeconds,10.f*DeltaSeconds)));
    if(FMath::Abs(Delta)<.0001f)RenderedHour=Hour;
    PreviewWeight=FMath::Min(1.f,PreviewWeight+DeltaSeconds*4.f);
    UpdateLighting();
}
void ACourseworkDaylight::UpdateLighting()
{
    const float Phase=(RenderedHour-6)/12.f;
    const float SolarElevation=65.f*FMath::Sin(Phase*PI);
    const float DayWeight=FMath::SmoothStep(0.f,12.f,SolarElevation);
    const float NightWeight=FMath::SmoothStep(0.f,4.f,-SolarElevation);
    const float Cloud=FMath::Clamp((WeatherCover-.1f)/.82f,0.f,1.f);
    Atmosphere->SetSkyLuminanceFactor(FLinearColor(DayWeight,DayWeight,DayWeight));
    Atmosphere->SetAerialPespectiveViewDistanceScale(DayWeight);
    const float Yaw=FMath::Lerp(-90.f,90.f,Phase);
    Sun->SetWorldRotation(FRotator(-SolarElevation,Yaw,0));
    const float SunStrength=FMath::SmoothStep(0.f,8.f,SolarElevation);
    // Zero removes a directional light from the render scene and changes the
    // atmosphere's source selection. Keep a negligible 0.00001-unit source
    // registered through the horizon; acceptance checks its actual raw value.
    Sun->SetIntensity(FMath::Max(.00001f,PreviewWeight*SunStrength*(4+8*FMath::Max(0.f,FMath::Sin(Phase*PI)))*WeatherDirect*FMath::Lerp(1.f,.4f,Cloud)));
    Sun->SetLightSourceAngle(FMath::Lerp(.5357f,8.f,Cloud));
    Sun->SetLightColor(FMath::Lerp(FLinearColor(1,.53f,.24f),FLinearColor(1,.96f,.87f),FMath::Clamp(SolarElevation/40.f,0.f,1.f)));
    // Cloud cover reduces the direct beam, but the diffuse sky remains an
    // independent source. Do not attenuate it a second time with cloud amount.
    // Calibrate the captured dome separately from its visible emissive scale:
    // cloudy illumination is broad sky fill, not weakened wall occlusion.
    // Round-1 Scheme B night sky calibration: keep black lower hemisphere and
    // continuous DayWeight transition while replacing double-blue tint (.35,.5,1)
    // with a neutral-cool night tint and calibrated fog-captured sky intensity.
    const float NightSkyIntensity=1.2f*FMath::Lerp(1.f,.85f,Cloud);
    Sky->SetIntensity(FMath::Lerp(NightSkyIntensity,.9f*WeatherDiffuse*FMath::Lerp(1.f,3.f,Cloud),DayWeight)*PreviewWeight);
    if(bDiagSkyIntensityOverride)Sky->SetIntensity(DiagSkyIntensity);
    Sky->SetLightColor(FMath::Lerp(FLinearColor(.88f,.93f,1.f),FLinearColor(1,.98f,.93f),DayWeight));
    if(bDiagSkyColorOverride)Sky->SetLightColor(DiagSkyColor);
    if(bDiagSkyLowerOverride){Sky->bLowerHemisphereIsBlack=bDiagSkyLowerBlack;Sky->LowerHemisphereColor=DiagSkyLowerColor;}
    // Night uses the authored night exposure, sky and fill lights. Previously
    // selecting 21:00 removed those fills and forced daylight exposure to zero,
    // making both household lights and the night guidance almost invisible.
    const float DayBlend=PreviewWeight*DayWeight;
    const bool OriginalNight=DayWeight<=KINDA_SMALL_NUMBER;
    for(const auto& S:Meshes)if(auto* C=S.Component.Get())if(auto* M=S.Original.Get())
    {
        UStaticMesh* Desired=M;
        for(const auto& Comparison:ComparisonMeshes)if(Comparison->GetName()==M->GetName()+TEXT("_Daylight")){Desired=Comparison;break;}
        if(C->GetStaticMesh()!=Desired)C->SetStaticMesh(Desired);
    }
    if(Exposure)Exposure->BlendWeight=DayBlend;
    if(LensEffects)LensEffects->BlendWeight=PreviewWeight;
    for(const auto& S:SkyParameters)if(auto* M=S.Material.Get())
    {for(const auto& P:S.Colors)M->SetVectorParameterValue(P.Key,FLinearColor(P.Value.R*NightWeight,P.Value.G*NightWeight,P.Value.B*NightWeight,P.Value.A));for(const auto& P:S.Brightness)M->SetScalarParameterValue(P.Key,P.Value*NightWeight);}
    // Clear sky stays with the atmosphere. Fade the optional cloud dome over
    // a broad elevation range; multiplying its original night tint by a white
    // daytime tint near zero elevation caused an abrupt horizon brightening.
    const float SkyDay=Cloud*FMath::SmoothStep(0.f,30.f,SolarElevation);
    for(const auto& S:WeatherSkies)if(auto* M=S.Material.Get())
    {
        for(const auto& P:S.Colors)
        {
            FLinearColor Day=P.Value;
            // The legacy night dome is emissive, not an albedo. A unit overall
            // multiplier clipped cloudy horizons after the inherited eye adaptation.
            if(P.Key==TEXT("Overall Color"))Day=FLinearColor(.06f,.06f,.06f);
            if(P.Key==TEXT("Zenith Color"))Day=FMath::Lerp(FLinearColor(.025f,.12f,.28f),FLinearColor(.27f,.28f,.29f),Cloud);
            if(P.Key==TEXT("Horizon color"))Day=FMath::Lerp(FLinearColor(.38f,.60f,.82f),FLinearColor(.50f,.51f,.52f),Cloud);
            if(P.Key==TEXT("Cloud color"))Day=FMath::Lerp(FLinearColor(.86f,.9f,.96f),FLinearColor(.38f,.39f,.40f),Cloud);
            M->SetVectorParameterValue(P.Key,FLinearColor(P.Value.R*NightWeight+Day.R*SkyDay,P.Value.G*NightWeight+Day.G*SkyDay,P.Value.B*NightWeight+Day.B*SkyDay,P.Value.A));
        }
        for(const auto& P:S.Brightness)M->SetScalarParameterValue(P.Key,P.Value*NightWeight*(P.Key==TEXT("Stars brightness")?1-Cloud*.9f:1));
        M->SetScalarParameterValue(TEXT("Cloud opacity"),FMath::Lerp(.22f,4.5f,Cloud));
        M->SetScalarParameterValue(TEXT("Cloud speed"),.03f);
        M->SetScalarParameterValue(TEXT("Sun height"),FMath::Max(0.f,SolarElevation/90));
        const FVector D=Sun->GetForwardVector();M->SetVectorParameterValue(TEXT("Light direction"),FMath::Lerp(S.Direction,FLinearColor(D.X,D.Y,D.Z,1),DayWeight));
    }
    BackgroundGround->SetVisibility(true);
    UpdateCelestial(SolarElevation,Cloud);
    Sky->SetVisibility(true);Sun->SetVisibility(true);
    for(const auto& S:Actors)if(auto* A=S.Actor.Get())
        A->SetActorHiddenInGame(S.Hidden||A->FindComponentByClass<USkyLightComponent>()||(!WeatherSkies.Num()&&!OriginalNight&&A->GetClass()->GetName().Contains(TEXT("Sky"))));
    for(const auto& S:Components)if(auto* C=S.Component.Get())
    {
        if(Cast<USkyLightComponent>(C)){C->SetVisibility(false,false);continue;}
        // Density alone still produces saturated fog at far sky distances.
        // Fade the opacity limit too, so its first nonzero density cannot add
        // a blue veil in a single frame at the horizon.
        if(auto* Fog=Cast<UExponentialHeightFogComponent>(C)){Fog->SetFogDensity(S.FogDensity*NightWeight);Fog->SetSecondFogDensity(S.SecondFogDensity*NightWeight);Fog->SetFogMaxOpacity(S.FogMaxOpacity*NightWeight);}
        if(auto* L=Cast<ULightComponent>(C))
        {
            // The two existing low-level interior bounce proxies must not vanish
            // by day while remaining free ambient light at night. Scale their
            // daytime contribution by diffuse weather, without adding fixtures.
            // The captured daytime sky supplies part of the bounce already;
            // keep this legacy proxy below its authored night contribution.
            const float BounceWeight=1-DayBlend+DayBlend*.8f*WeatherDiffuse;
            if(S.AmbientIntensity>=0)L->SetIntensity(S.AmbientIntensity*(C->GetOwner()->GetName().StartsWith(TEXT("CourseworkNightAmbient_"))?BounceWeight:NightWeight));
            if(CelestialMaterial&&Cast<UDirectionalLightComponent>(L))L->SetIntensity(0);
            C->SetVisibility(S.Visible,false);
        }
        else C->SetVisibility(S.Visible&&(!C->GetOwner()->GetClass()->GetName().Contains(TEXT("Sky"))||OriginalNight||WeatherSkies.Num()>0),false);
    }
    // Component visibility updates are sent at the end of the activation frame.
    // A .1-second timer can expire in that same frame under a low frame rate.
    // Fence on the following frame, then enable atmosphere only after the old
    // static sky has actually left the render scene. No blocking GPU flush.
    if(!Atmosphere->IsVisible()&&GFrameCounter>=AtmosphereFenceFrame)
    {
        if(!bAtmosphereFenceStarted){AtmosphereReadyFence.BeginFence();bAtmosphereFenceStarted=true;}
        if(AtmosphereReadyFence.IsFenceComplete())Atmosphere->SetVisibility(true);
    }
}
void ACourseworkDaylight::Restore()
{
    if(!bActive)return;
    bAtmosphereFenceStarted=false;AtmosphereFenceFrame=0;
    BackgroundGround->SetVisibility(false);
    Moon->SetVisibility(false);Moon->SetIntensity(0);CelestialSunAmount=CelestialMoonAmount=CelestialStarAmount=0;
    Sun->SetVisibility(false);Sun->SetIntensity(0);Atmosphere->SetVisibility(false);Sky->SetVisibility(false);
    if(Exposure){Exposure->Destroy();Exposure=nullptr;}
    if(LensEffects){LensEffects->Destroy();LensEffects=nullptr;}
    for(const auto& S:WeatherSkies)if(S.Mesh.IsValid()&&S.Original.IsValid())S.Mesh->SetMaterial(S.Slot,S.Original.Get());WeatherSkies.Empty();
    for(const auto& S:SkyParameters)if(auto* M=S.Material.Get()){for(const auto& P:S.Colors)M->SetVectorParameterValue(P.Key,P.Value);for(const auto& P:S.Brightness)M->SetScalarParameterValue(P.Key,P.Value);}
    for(const auto& S:Meshes)if(auto* C=S.Component.Get())if(auto* M=S.Original.Get())C->SetStaticMesh(M);
    for(const auto& State:Actors)if(auto* A=State.Actor.Get()){A->SetActorHiddenInGame(State.Hidden);A->SetActorTickEnabled(State.Tick);}
    for(const auto& State:Components)if(auto* C=State.Component.Get()){if(State.AmbientIntensity>=0)if(auto* L=Cast<ULightComponent>(C))L->SetIntensity(State.AmbientIntensity);if(auto* D=Cast<UDirectionalLightComponent>(C))D->SetAtmosphereSunLight(State.AtmosphereSun);if(auto* Fog=Cast<UExponentialHeightFogComponent>(C)){Fog->SetFogDensity(State.FogDensity);Fog->SetSecondFogDensity(State.SecondFogDensity);Fog->SetFogMaxOpacity(State.FogMaxOpacity);}C->SetVisibility(State.Visible,false);}
    bActive=false;SetActorTickEnabled(false);OriginalMeshReferences.Empty();
    if(bChangedSkyTimeSlice)if(auto* CVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkyLight.RealTimeReflectionCapture.TimeSlice")))if(CVar->GetInt()==0)CVar->SetWithCurrentPriority(OriginalSkyTimeSlice);
    bChangedSkyTimeSlice=false;
}
bool ACourseworkDaylight::CheckRestored()const
{
    if(bActive||IsActorTickEnabled()||BackgroundGround->IsVisible()||Moon->IsVisible()||Moon->Intensity>0||Sun->IsVisible()||Sky->IsVisible()||Atmosphere->IsVisible()||Exposure||LensEffects)return false;
    for(const auto& S:SkyParameters)if(auto* M=S.Material.Get())
    {for(const auto& P:S.Colors){FLinearColor Color;if(!M->GetVectorParameterValue(FMaterialParameterInfo(P.Key),Color)||!Color.Equals(P.Value,.000001f))return false;}for(const auto& P:S.Brightness){float Value=0;if(!M->GetScalarParameterValue(FMaterialParameterInfo(P.Key),Value)||!FMath::IsNearlyEqual(Value,P.Value,.000001f))return false;}}
    if(auto* CVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkyLight.RealTimeReflectionCapture.TimeSlice")))if(CVar->GetInt()!=OriginalSkyTimeSlice)return false;
    for(const auto& S:Meshes)if(auto* C=S.Component.Get())if(C->GetStaticMesh()!=S.Original.Get())return false;
    for(const auto& S:Actors)if(auto* A=S.Actor.Get())if(A->IsHidden()!=S.Hidden||A->IsActorTickEnabled()!=S.Tick)return false;
    for(const auto& S:Components)if(auto* C=S.Component.Get())
    {
        if(C->IsVisible()!=S.Visible)return false;
        if(auto* D=Cast<UDirectionalLightComponent>(C))if(D->bAtmosphereSunLight!=S.AtmosphereSun)return false;
        if(auto* Fog=Cast<UExponentialHeightFogComponent>(C))if(!FMath::IsNearlyEqual(Fog->FogDensity,S.FogDensity)||!FMath::IsNearlyEqual(Fog->SecondFogData.FogDensity,S.SecondFogDensity)||!FMath::IsNearlyEqual(Fog->FogMaxOpacity,S.FogMaxOpacity))return false;
        if(S.AmbientIntensity>=0)if(auto* L=Cast<ULightComponent>(C))if(!FMath::IsNearlyEqual(L->Intensity,S.AmbientIntensity))return false;
    }
    return true;
}
float ACourseworkDaylight::GetSunIntensity()const{return Sun->Intensity;}
FRotator ACourseworkDaylight::GetSunRotation()const{return Sun->GetComponentRotation();}
void ACourseworkDaylight::SetWeather(float Cover,float Direct,float Diffuse,float Light)
{WeatherCover=FMath::Clamp(Cover,.1f,.92f);WeatherDirect=FMath::Clamp(Direct,.01f,1.f);WeatherDiffuse=Diffuse;WeatherLight=Light;}
bool ACourseworkDaylight::IsSunShadowed()const{return Sun->CastShadows&&Sun->DynamicShadowDistanceMovableLight>=5000;}
void ACourseworkDaylight::EndPlay(const EEndPlayReason::Type Reason){Restore();Super::EndPlay(Reason);}

float ACourseworkDaylight::GetSkyIntensity()const{return Sky->Intensity;}
bool ACourseworkDaylight::UsesRealtimeSky()const{return Sky->IsRealTimeCaptureEnabled();}

float ACourseworkDaylight::GetRenderedElevation()const
{const float Height=float(-GetSunRotation().Vector().Z);return FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Height,0.f,1.f)));}
bool ACourseworkDaylight::IsAtmosphereVisible()const{return Atmosphere&&Atmosphere->IsVisible();}
bool ACourseworkDaylight::IsSkyLowerHemisphereBlack()const{return Sky?Sky->bLowerHemisphereIsBlack:true;}
FLinearColor ACourseworkDaylight::GetSkyLowerHemisphereColor()const{return Sky?Sky->LowerHemisphereColor:FLinearColor::Black;}
FLinearColor ACourseworkDaylight::GetSkyLightColor()const{return Sky?Sky->GetLightColor():FLinearColor::Black;}
void ACourseworkDaylight::SetDiagSkyIntensity(float Value){bDiagSkyIntensityOverride=true;DiagSkyIntensity=Value;if(bActive)UpdateLighting();}
void ACourseworkDaylight::ClearDiagSkyIntensity(){bDiagSkyIntensityOverride=false;if(bActive)UpdateLighting();}
void ACourseworkDaylight::SetDiagSkyColor(FLinearColor Color){bDiagSkyColorOverride=true;DiagSkyColor=Color;if(bActive)UpdateLighting();}
void ACourseworkDaylight::ClearDiagSkyColor(){bDiagSkyColorOverride=false;if(bActive)UpdateLighting();}
void ACourseworkDaylight::SetDiagSkyLowerHemisphere(bool bBlack,FLinearColor Color)
{
    bDiagSkyLowerOverride=true;bDiagSkyLowerBlack=bBlack;DiagSkyLowerColor=Color;
    if(Sky){Sky->bLowerHemisphereIsBlack=bBlack;Sky->SetLowerHemisphereColor(Color);Sky->MarkRenderStateDirty();}
    if(bActive)UpdateLighting();
}
void ACourseworkDaylight::ClearDiagSkyLowerHemisphere()
{
    bDiagSkyLowerOverride=false;bDiagSkyLowerBlack=true;DiagSkyLowerColor=FLinearColor::Black;
    if(Sky){Sky->bLowerHemisphereIsBlack=true;Sky->SetLowerHemisphereColor(FLinearColor::Black);Sky->MarkRenderStateDirty();}
    if(bActive)UpdateLighting();
}
