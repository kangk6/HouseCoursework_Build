#include "CourseworkHUD.h"
#include "CourseworkDaylight.h"
#include "Components/LightComponent.h"
#include "Components/ReflectionCaptureComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "UnrealClient.h"

namespace
{
enum class EDiagLightPreset : uint8 { AllOn, HallOff, AllOff, HallDim35, SingleRoomOff, SingleRoomLevel };
enum class EDiagAction : uint8
{
    None,
    NoSkyLight,
    NoDirectional,
    NoAO,
    NoShadows,
    Unlit,
    ProbeSkyIntensity,
    ProbeSkyColor,
    ProbeSkyColorAndIntensity,
    ProbeSkyLower,
    ProbeSkyColorAndLower,
    FixtureOnlyEmissive,
    FixtureOnlyPointLight,
    FixtureEmissivePower,
    NoReflectionEnv,
    SmartNightPartial,
    SmartNightAuto,
    SmartReadingPartial,
    SmartFadeStep
};

struct FDiagView
{
    FString Id;
    FVector Position;
    FVector Focus;
};

struct FDiagCase
{
    FString Name;
    float Hour = 21.f;
    int32 WeatherKind = 0; // 0=clear, 3=rain
    FDiagView View;
    EDiagLightPreset LightPreset = EDiagLightPreset::AllOn;
    bool bFixedExposure = false;
    EDiagAction Action = EDiagAction::None;
    float ProbeFloat = 0.f;
    bool bProbeLowerBlack = true;
    FLinearColor ProbeLowerColor = FLinearColor::Black;
    FString TargetFixture;
    FLinearColor ProbeSkyColor = FLinearColor::White;
    int32 SingleOffRoom = -1;
    float SingleRoomLevel = 1.f;
};

struct FEffectiveExposureSnapshot
{
    int32 ShowFlagEyeAdaptation = -1;
    int32 MethodOverrideCVar = -999;
    int32 ExtendLuminanceRange = -1;
    FString WinningMethodVol = TEXT("default");
    float WinningMethodPriority = -FLT_MAX;
    int32 EffectiveMethod = 0; // 0=Histogram, 1=Basic, 2=Manual (EAutoExposureMethod)
    bool bApplyPhysicalCamera = true;
    FString WinningBiasVol = TEXT("default");
    float EffectiveBias = 0.f;
    float EffectiveMinBrightness = 0.f;
    float EffectiveMaxBrightness = 0.f;
    float EffectiveSpeedUp = 0.f;
    float EffectiveSpeedDown = 0.f;
    bool bLocalExpOverride = false;
    float LocalExpHighlight = 1.f;
    float LocalExpShadow = 1.f;
    int32 ActiveVolumeCount = 0;
};

FEffectiveExposureSnapshot InspectEffectiveExposure(UWorld* World, const FVector& CamLoc)
{
    FEffectiveExposureSnapshot Out;
    if (World && World->GetGameViewport())
    {
        Out.ShowFlagEyeAdaptation = World->GetGameViewport()->EngineShowFlags.EyeAdaptation ? 1 : 0;
    }
    if (auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.EyeAdaptation.MethodOverride")))
    {
        Out.MethodOverrideCVar = CVar->GetInt();
    }
    if (auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange")))
    {
        Out.ExtendLuminanceRange = CVar->GetInt();
    }

    TArray<APostProcessVolume*> Volumes;
    for (TActorIterator<APostProcessVolume> It(World); It; ++It)
    {
        APostProcessVolume* V = *It;
        if (!V || !V->bEnabled || V->BlendWeight <= 0.f) continue;
        if (!V->bUnbound && !V->EncompassesPoint(CamLoc, 0.f, nullptr)) continue;
        Volumes.Add(V);
    }
    Volumes.Sort([](const APostProcessVolume& A, const APostProcessVolume& B) { return A.Priority < B.Priority; });
    Out.ActiveVolumeCount = Volumes.Num();

    for (APostProcessVolume* V : Volumes)
    {
        const FPostProcessSettings& S = V->Settings;
        const float W = FMath::Clamp(V->BlendWeight, 0.f, 1.f);
        if (S.bOverride_AutoExposureMethod && W >= 0.5f)
        {
            Out.EffectiveMethod = int32(S.AutoExposureMethod);
            Out.WinningMethodVol = V->GetName();
            Out.WinningMethodPriority = V->Priority;
        }
        if (S.bOverride_AutoExposureApplyPhysicalCameraExposure && W >= 0.5f)
        {
            Out.bApplyPhysicalCamera = S.AutoExposureApplyPhysicalCameraExposure;
        }
        if (S.bOverride_AutoExposureBias)
        {
            Out.EffectiveBias = FMath::Lerp(Out.EffectiveBias, S.AutoExposureBias, W);
            Out.WinningBiasVol = V->GetName();
        }
        if (S.bOverride_AutoExposureMinBrightness)
        {
            Out.EffectiveMinBrightness = FMath::Lerp(Out.EffectiveMinBrightness, S.AutoExposureMinBrightness, W);
        }
        if (S.bOverride_AutoExposureMaxBrightness)
        {
            Out.EffectiveMaxBrightness = FMath::Lerp(Out.EffectiveMaxBrightness, S.AutoExposureMaxBrightness, W);
        }
        if (S.bOverride_AutoExposureSpeedUp)
        {
            Out.EffectiveSpeedUp = FMath::Lerp(Out.EffectiveSpeedUp, S.AutoExposureSpeedUp, W);
        }
        if (S.bOverride_AutoExposureSpeedDown)
        {
            Out.EffectiveSpeedDown = FMath::Lerp(Out.EffectiveSpeedDown, S.AutoExposureSpeedDown, W);
        }
        if (S.bOverride_LocalExposureHighlightContrastScale)
        {
            Out.bLocalExpOverride = true;
            Out.LocalExpHighlight = FMath::Lerp(Out.LocalExpHighlight, S.LocalExposureHighlightContrastScale, W);
        }
        if (S.bOverride_LocalExposureShadowContrastScale)
        {
            Out.bLocalExpOverride = true;
            Out.LocalExpShadow = FMath::Lerp(Out.LocalExpShadow, S.LocalExposureShadowContrastScale, W);
        }
    }

    // Reflect exact UE 5.3.2 PostProcessEyeAdaptation.cpp precedence:
    // ShowFlag.EyeAdaptation==0 forces Manual(2); else MethodOverrideCVar 1/2/3 overrides volume.
    if (Out.ShowFlagEyeAdaptation == 0)
    {
        Out.EffectiveMethod = int32(EAutoExposureMethod::AEM_Manual);
    }
    else if (Out.MethodOverrideCVar == 1)
    {
        Out.EffectiveMethod = int32(EAutoExposureMethod::AEM_Histogram);
    }
    else if (Out.MethodOverrideCVar == 2)
    {
        Out.EffectiveMethod = int32(EAutoExposureMethod::AEM_Basic);
    }
    else if (Out.MethodOverrideCVar == 3)
    {
        Out.EffectiveMethod = int32(EAutoExposureMethod::AEM_Manual);
    }
    return Out;
}

const TCHAR* MethodName(int32 Method)
{
    switch (Method)
    {
    case int32(EAutoExposureMethod::AEM_Histogram): return TEXT("AEM_Histogram");
    case int32(EAutoExposureMethod::AEM_Basic): return TEXT("AEM_Basic");
    case int32(EAutoExposureMethod::AEM_Manual): return TEXT("AEM_Manual");
    default: return TEXT("Unknown");
    }
}

FString EscapeJson(const FString& In)
{
    return In.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\""));
}
constexpr float kDiagFixedManualBias = 2.0f;
constexpr int32 kDiagWeatherSeed = 2471;
} // namespace

void ACourseworkHUD::TickLightingDiagnostic()
{
    if (!bLightingReady) return;

    enum class EDiagPhase : uint8 { Init, SetupCase, WaitSettle, WaitShot, Finish };
    struct FDiagState
    {
        EDiagPhase Phase = EDiagPhase::Init;
        int32 Stage = 1;
        int32 Index = 0;
        FString OutDir;
        TArray<FDiagCase> Cases;
        TArray<FString> Records;
        TWeakObjectPtr<APostProcessVolume> FixedExpVolume;
        FDelegateHandle ShotDelegateHandle;
        double EnteredAt = 0.0;
        uint64 EnteredFrame = 0;
        double ShotRequestedAt = 0.0;
        uint64 ShotRequestedFrame = 0;
        FString PendingShotPath;
        FString PendingPreShotJson;
        bool bCallbackFired = false;
        double CallbackAt = 0.0;
        uint64 CallbackFrame = 0;
        int32 SavedMethodOverride = -1;
        TArray<TPair<TWeakObjectPtr<UMaterialInstanceDynamic>, float>> SavedEmissivePowers;
    };
    static FDiagState D;

    UWorld* World = GetWorld();
    auto* PC = GetOwningPlayerController();
    auto* Player = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
    if (!World || !PC || !Player) return;
    const double Now = World->GetRealTimeSeconds();

    auto SetShowFlag = [PC](const TCHAR* Flag, bool Enabled)
    {
        PC->ConsoleCommand(FString::Printf(TEXT("showflag.%s %d"), Flag, Enabled ? 1 : 0));
    };

    auto SetMethodOverride = [](int32 Val)
    {
        if (auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.EyeAdaptation.MethodOverride")))
        {
            CVar->Set(Val, ECVF_SetByConsole);
        }
    };

    auto ApplyLightPreset = [this](EDiagLightPreset Preset, int32 SingleOffRoom = -1, float SingleRoomLevel = 1.f)
    {
        if (Preset == EDiagLightPreset::AllOn)
        {
            for (int32 R = 0; R < CourseworkRooms::Count; ++R) SetRoomLighting(R, true, 1.f);
        }
        else if (Preset == EDiagLightPreset::HallOff)
        {
            for (int32 R = 0; R < CourseworkRooms::Count; ++R) SetRoomLighting(R, R != 8, 1.f);
        }
        else if (Preset == EDiagLightPreset::HallDim35)
        {
            for (int32 R = 0; R < CourseworkRooms::Count; ++R) SetRoomLighting(R, true, R == 8 ? 0.35f : 1.f);
        }
        else if (Preset == EDiagLightPreset::SingleRoomOff)
        {
            for (int32 R = 0; R < CourseworkRooms::Count; ++R) SetRoomLighting(R, R != SingleOffRoom, 1.f);
        }
        else if (Preset == EDiagLightPreset::SingleRoomLevel)
        {
            for (int32 R = 0; R < CourseworkRooms::Count; ++R)
            {
                if (R == SingleOffRoom)
                {
                    const bool On = SingleRoomLevel > 0.0001f;
                    SetRoomLighting(R, On, On ? SingleRoomLevel : 0.f);
                }
                else
                {
                    SetRoomLighting(R, true, 1.f);
                }
            }
        }
        else
        {
            for (int32 R = 0; R < CourseworkRooms::Count; ++R) SetRoomLighting(R, false, 1.f);
        }
    };

    auto VerifyLightPreset = [this](EDiagLightPreset Preset, int32 SingleOffRoom = -1, float SingleRoomLevel = 1.f) -> bool
    {
        for (int32 R = 0; R < CourseworkRooms::Count; ++R)
        {
            if (Preset == EDiagLightPreset::SingleRoomLevel && R == SingleOffRoom)
            {
                const bool ExpectedOn = SingleRoomLevel > 0.0001f;
                if (IsRoomLightOn(R) != ExpectedOn) return false;
                if (ExpectedOn && !FMath::IsNearlyEqual(GetRoomBrightness(R), SingleRoomLevel, 0.005f)) return false;
                continue;
            }
            const bool ExpectedOn = (Preset == EDiagLightPreset::AllOn)
                || (Preset == EDiagLightPreset::HallDim35)
                || (Preset == EDiagLightPreset::SingleRoomLevel)
                || (Preset == EDiagLightPreset::HallOff && R != 8)
                || (Preset == EDiagLightPreset::SingleRoomOff && R != SingleOffRoom);
            if (IsRoomLightOn(R) != ExpectedOn) return false;
            if (Preset == EDiagLightPreset::HallDim35 && R == 8 && !FMath::IsNearlyEqual(GetRoomBrightness(8), 0.35f, 0.01f)) return false;
        }
        return true;
    };

    auto RestoreCaseAction = [&](const FDiagCase& C)
    {
        if (C.Action == EDiagAction::NoSkyLight) SetShowFlag(TEXT("SkyLighting"), true);
        else if (C.Action == EDiagAction::NoDirectional) SetShowFlag(TEXT("DirectionalLights"), true);
        else if (C.Action == EDiagAction::NoAO) SetShowFlag(TEXT("AmbientOcclusion"), true);
        else if (C.Action == EDiagAction::NoShadows) SetShowFlag(TEXT("DynamicShadows"), true);
        else if (C.Action == EDiagAction::Unlit) SetShowFlag(TEXT("Lighting"), true);
        else if (C.Action == EDiagAction::NoReflectionEnv) SetShowFlag(TEXT("ReflectionEnvironment"), true);
        else if (C.Action == EDiagAction::SmartNightPartial || C.Action == EDiagAction::SmartNightAuto || C.Action == EDiagAction::SmartReadingPartial || C.Action == EDiagAction::SmartFadeStep)
        {
            SetSmartLightingScene(0);
            ApplyLightPreset(EDiagLightPreset::AllOn);
        }
        else if (C.Action == EDiagAction::ProbeSkyIntensity)
        {
            if (Daylight) Daylight->ClearDiagSkyIntensity();
        }
        else if (C.Action == EDiagAction::ProbeSkyColor)
        {
            if (Daylight) Daylight->ClearDiagSkyColor();
        }
        else if (C.Action == EDiagAction::ProbeSkyColorAndIntensity)
        {
            if (Daylight)
            {
                Daylight->ClearDiagSkyColor();
                Daylight->ClearDiagSkyIntensity();
            }
        }
        else if (C.Action == EDiagAction::ProbeSkyLower)
        {
            if (Daylight) Daylight->ClearDiagSkyLowerHemisphere();
        }
        else if (C.Action == EDiagAction::ProbeSkyColorAndLower)
        {
            if (Daylight)
            {
                Daylight->ClearDiagSkyColor();
                Daylight->ClearDiagSkyLowerHemisphere();
            }
        }
        else if (C.Action == EDiagAction::FixtureOnlyEmissive || C.Action == EDiagAction::FixtureOnlyPointLight)
        {
            ApplyLightPreset(C.LightPreset);
        }
        else if (C.Action == EDiagAction::FixtureEmissivePower)
        {
            for (const auto& Pair : D.SavedEmissivePowers)
            {
                if (auto* MID = Pair.Key.Get()) MID->SetScalarParameterValue(TEXT("EmmisivePower"), Pair.Value);
            }
            D.SavedEmissivePowers.Empty();
            ApplyLightPreset(C.LightPreset);
        }
    };

    auto BuildFixtureAudit = [&](const FString& FixtureName, int32& OutLights, int32& OutGlows, bool& OutLightsZero, bool& OutGlowsZero, bool& OutEmissiveMatch, float ExpectedEmissive) -> FString
    {
        OutLights = 0; OutGlows = 0;
        OutLightsZero = true; OutGlowsZero = true; OutEmissiveMatch = true;
        if (FixtureName.IsEmpty()) return TEXT("null");
        TArray<FString> LightRows, GlowRows;
        for (const auto& L : ControlledLights)
        {
            if (L.Component.IsValid() && L.Component->GetOwner() && L.Component->GetOwner()->GetName() == FixtureName)
            {
                ++OutLights;
                const float Int = L.Component->Intensity;
                const bool Vis = L.Component->IsVisible();
                if (Int > 0.001f || Vis) OutLightsZero = false;
                LightRows.Add(FString::Printf(TEXT("{\"comp\":\"%s\",\"intensity\":%.4f,\"visible\":%s}"),
                    *EscapeJson(L.Component->GetName()), Int, Vis ? TEXT("true") : TEXT("false")));
            }
        }
        for (const auto& G : ControlledGlows)
        {
            if (G.Mesh.IsValid() && G.Mesh->GetOwner() && G.Mesh->GetOwner()->GetName() == FixtureName && G.Material.IsValid())
            {
                ++OutGlows;
                float LevelVal = -1.f, EmVal = -1.f;
                G.Material->GetScalarParameterValue(FMaterialParameterInfo(G.Parameter), LevelVal);
                G.Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("EmmisivePower")), EmVal);
                if (LevelVal > 0.001f) OutGlowsZero = false;
                if (!FMath::IsNearlyEqual(EmVal, ExpectedEmissive, 0.01f)) OutEmissiveMatch = false;
                const FString MatName = G.Material->Parent ? G.Material->Parent->GetName() : G.Material->GetName();
                GlowRows.Add(FString::Printf(TEXT("{\"mesh\":\"%s\",\"slot\":%d,\"parent_mat\":\"%s\",\"param\":\"%s\",\"level\":%.4f,\"emissive_power\":%.4f}"),
                    *EscapeJson(G.Mesh->GetName()), G.Slot, *EscapeJson(MatName), *EscapeJson(G.Parameter.ToString()), LevelVal, EmVal));
            }
        }
        return FString::Printf(TEXT("{\"target\":\"%s\",\"matched_lights\":%d,\"matched_glows\":%d,\"lights\":[%s],\"glows\":[%s]}"),
            *EscapeJson(FixtureName), OutLights, OutGlows, *FString::Join(LightRows, TEXT(",")), *FString::Join(GlowRows, TEXT(",")));
    };

    if (D.Phase == EDiagPhase::Init)
    {
        D = FDiagState();
        FParse::Value(FCommandLine::Get(), TEXT("HouseDiagStage="), D.Stage);
        D.Stage = FMath::Clamp(D.Stage, 1, 7);
        if (!FParse::Value(FCommandLine::Get(), TEXT("HouseDiagOutDir="), D.OutDir) || D.OutDir.IsEmpty())
        {
            D.OutDir = FPaths::ProjectSavedDir() / FString::Printf(TEXT("Acceptance/LightingVisualReview20261129/ValidDiag_Stage%d"), D.Stage);
        }
        IFileManager::Get().MakeDirectory(*D.OutDir, true);

        if (auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.EyeAdaptation.MethodOverride")))
        {
            D.SavedMethodOverride = CVar->GetInt();
        }

        // Disable startup cover cleanly so camera fade is verified 0 before any shot.
        bStartupCover = false;
        if (PC->PlayerCameraManager) PC->PlayerCameraManager->StopCameraFade();
        SetPanel(0);
        SetSmartLightingScene(0);
        ResetKitchenAlarm();
        RestoreEnergyComparison();
        InitializeTimeOfDay();
        SetTimeFlowing(false);
        Weather.Initialize(kDiagWeatherSeed, false);

        Player->GetCharacterMovement()->StopMovementImmediately();
        Player->GetCharacterMovement()->DisableMovement();
        Player->SetActorEnableCollision(false);
        PC->SetIgnoreMoveInput(true);
        PC->SetIgnoreLookInput(true);

        // Single unambiguous fixed-exposure volume: AEM_Manual + ApplyPhysicalCamera=false + Bias=+2.0 EV.
        // Used ONLY when Case.bFixedExposure==true (with r.EyeAdaptation.MethodOverride=3 and ShowFlag.EyeAdaptation=1).
        auto* Vol = World->SpawnActor<APostProcessVolume>();
        Vol->bUnbound = true;
        Vol->bEnabled = true;
        Vol->Priority = 1000.f;
        Vol->BlendWeight = 0.f;
        Vol->Settings.bOverride_AutoExposureMethod = true;
        Vol->Settings.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
        Vol->Settings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
        Vol->Settings.AutoExposureApplyPhysicalCameraExposure = false;
        Vol->Settings.bOverride_AutoExposureBias = true;
        Vol->Settings.AutoExposureBias = kDiagFixedManualBias;
        Vol->Settings.bOverride_AutoExposureBiasCurve = true;
        Vol->Settings.AutoExposureBiasCurve = nullptr;
        D.FixedExpVolume = Vol;

        D.ShotDelegateHandle = FScreenshotRequest::OnScreenshotRequestProcessed().AddLambda([World]()
        {
            D.bCallbackFired = true;
            D.CallbackFrame = GFrameCounter;
            D.CallbackAt = World ? World->GetRealTimeSeconds() : 0.0;
        });

        const FDiagView RearCorner{TEXT("rear_corner"), FVector(-2920.f, 8350.f, 220.f), FVector(-2150.f, 9250.f, 280.f)};
        const FDiagView RearStraight{TEXT("rear_straight"), FVector(-2020.f, 8360.f, 185.f), FVector(-2020.f, 9040.f, 260.f)};
        const FDiagView HallSconce{TEXT("hall2f_sconce"), FVector(-1780.f, 10060.f, 413.f), FVector(-2150.f, 10115.f, 468.f)};
        const FDiagView HallStairs{TEXT("hall2f_stairs"), FVector(-2290.f, 10045.f, 413.f), FVector(-1950.f, 10025.f, 455.f)};
        const FDiagView MasterBed{TEXT("master_bedroom"), FVector(-2280.f, 9470.f, 413.f), FVector(-2340.f, 9293.f, 380.f)};

        if (D.Stage == 1)
        {
            struct FEnv { const TCHAR* Tag; float Hour; int32 Weather; };
            const FEnv Envs[] = {
                {TEXT("21_clear"), 21.f, 0},
                {TEXT("21_rain"), 21.f, 3},
                {TEXT("00_clear"), 0.f, 0},
                {TEXT("00_rain"), 0.f, 3},
            };
            const FDiagView Views[] = {RearCorner, RearStraight, HallSconce, HallStairs};
            for (const FEnv& E : Envs)
            {
                for (const FDiagView& V : Views)
                {
                    D.Cases.Add({FString::Printf(TEXT("S1_%s_%s_defexp"), E.Tag, *V.Id), E.Hour, E.Weather, V, EDiagLightPreset::AllOn, false, EDiagAction::None});
                    D.Cases.Add({FString::Printf(TEXT("S1_%s_%s_fixexp"), E.Tag, *V.Id), E.Hour, E.Weather, V, EDiagLightPreset::AllOn, true, EDiagAction::None});
                }
            }
            // Lights-off baselines at 21:00 clear (Room 8 OFF vs All Rooms OFF)
            D.Cases.Add({TEXT("S1_21_clear_hall2f_sconce_halloff_defexp"), 21.f, 0, HallSconce, EDiagLightPreset::HallOff, false, EDiagAction::None});
            D.Cases.Add({TEXT("S1_21_clear_hall2f_sconce_halloff_fixexp"), 21.f, 0, HallSconce, EDiagLightPreset::HallOff, true, EDiagAction::None});
            D.Cases.Add({TEXT("S1_21_clear_hall2f_stairs_halloff_fixexp"), 21.f, 0, HallStairs, EDiagLightPreset::HallOff, true, EDiagAction::None});
            D.Cases.Add({TEXT("S1_21_clear_rear_corner_alloff_fixexp"), 21.f, 0, RearCorner, EDiagLightPreset::AllOff, true, EDiagAction::None});
            D.Cases.Add({TEXT("S1_21_clear_hall2f_sconce_alloff_fixexp"), 21.f, 0, HallSconce, EDiagLightPreset::AllOff, true, EDiagAction::None});
            D.Cases.Add({TEXT("S1_21_clear_master_bedroom_alloff_defexp"), 21.f, 0, MasterBed, EDiagLightPreset::AllOff, false, EDiagAction::None});
            D.Cases.Add({TEXT("S1_21_clear_master_bedroom_alloff_fixexp"), 21.f, 0, MasterBed, EDiagLightPreset::AllOff, true, EDiagAction::None});
        }
        else if (D.Stage == 2)
        {
            // Stage 2: single-variable isolations & separated sky probes (each restores baseline after callback)
            struct FEnv { const TCHAR* Tag; float Hour; int32 Weather; };
            const FEnv Envs[] = {
                {TEXT("21_clear"), 21.f, 0},
                {TEXT("21_rain"), 21.f, 3},
                {TEXT("00_clear"), 0.f, 0},
                {TEXT("00_rain"), 0.f, 3},
            };
            for (const FEnv& E : Envs)
            {
                D.Cases.Add({FString::Printf(TEXT("S2_%s_rear_baseline"), E.Tag), E.Hour, E.Weather, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::None});
                D.Cases.Add({FString::Printf(TEXT("S2_%s_rear_no_skylight"), E.Tag), E.Hour, E.Weather, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::NoSkyLight});
                D.Cases.Add({FString::Printf(TEXT("S2_%s_rear_no_directional"), E.Tag), E.Hour, E.Weather, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::NoDirectional});
                if (E.Hour == 21.f && E.Weather == 0)
                {
                    D.Cases.Add({FString::Printf(TEXT("S2_%s_rear_no_ao"), E.Tag), E.Hour, E.Weather, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::NoAO});
                    D.Cases.Add({FString::Printf(TEXT("S2_%s_rear_no_shadows"), E.Tag), E.Hour, E.Weather, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::NoShadows});
                    D.Cases.Add({FString::Printf(TEXT("S2_%s_rear_unlit"), E.Tag), E.Hour, E.Weather, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::Unlit});
                }
                // Separated sky probe A: Intensity ONLY (bLowerHemisphereIsBlack stays true)
                D.Cases.Add({FString::Printf(TEXT("S2_%s_rear_probe_skyint_0p5"), E.Tag), E.Hour, E.Weather, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyIntensity, 0.5f});
                D.Cases.Add({FString::Printf(TEXT("S2_%s_rear_probe_skyint_1p5"), E.Tag), E.Hour, E.Weather, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyIntensity, 1.5f});
                // Separated sky probe B: LowerHemisphereColor ONLY (Sky->Intensity stays baseline 0.08)
                D.Cases.Add({FString::Printf(TEXT("S2_%s_rear_probe_lower_dim"), E.Tag), E.Hour, E.Weather, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyLower, 0.f, false, FLinearColor(0.08f, 0.12f, 0.18f)});
                D.Cases.Add({FString::Printf(TEXT("S2_%s_rear_probe_lower_med"), E.Tag), E.Hour, E.Weather, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyLower, 0.f, false, FLinearColor(0.25f, 0.35f, 0.50f)});
            }

            // Indoor all-lights-OFF bleed check for each separated sky probe independently (21:00 clear)
            const FDiagView BleedViews[] = {MasterBed, HallSconce};
            for (const FDiagView& V : BleedViews)
            {
                D.Cases.Add({FString::Printf(TEXT("S2_bleed_%s_baseline"), *V.Id), 21.f, 0, V, EDiagLightPreset::AllOff, true, EDiagAction::None});
                D.Cases.Add({FString::Printf(TEXT("S2_bleed_%s_skyint_0p5"), *V.Id), 21.f, 0, V, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyIntensity, 0.5f});
                D.Cases.Add({FString::Printf(TEXT("S2_bleed_%s_skyint_1p5"), *V.Id), 21.f, 0, V, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyIntensity, 1.5f});
                D.Cases.Add({FString::Printf(TEXT("S2_bleed_%s_lower_dim"), *V.Id), 21.f, 0, V, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyLower, 0.f, false, FLinearColor(0.08f, 0.12f, 0.18f)});
                D.Cases.Add({FString::Printf(TEXT("S2_bleed_%s_lower_med"), *V.Id), 21.f, 0, V, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyLower, 0.f, false, FLinearColor(0.25f, 0.35f, 0.50f)});
            }

            // 2F sconce (SM_Lamp_E3) shade emission vs local point-light separation (21:00 clear)
            D.Cases.Add({TEXT("S2_sconce_baseline_fixexp"), 21.f, 0, HallSconce, EDiagLightPreset::AllOn, true, EDiagAction::None});
            D.Cases.Add({TEXT("S2_sconce_only_emissive_fixexp"), 21.f, 0, HallSconce, EDiagLightPreset::AllOn, true, EDiagAction::FixtureOnlyEmissive, 0.f, true, FLinearColor::Black, TEXT("SM_Lamp_E3")});
            D.Cases.Add({TEXT("S2_sconce_only_pointlight_fixexp"), 21.f, 0, HallSconce, EDiagLightPreset::AllOn, true, EDiagAction::FixtureOnlyPointLight, 0.f, true, FLinearColor::Black, TEXT("SM_Lamp_E3")});
            D.Cases.Add({TEXT("S2_sconce_baseline_defexp"), 21.f, 0, HallSconce, EDiagLightPreset::AllOn, false, EDiagAction::None});

            // 2F stairs sconce (SM_Lamp_E3) emission vs local point-light separation (21:00 clear)
            D.Cases.Add({TEXT("S2_stairs_baseline_fixexp"), 21.f, 0, HallStairs, EDiagLightPreset::AllOn, true, EDiagAction::None});
            D.Cases.Add({TEXT("S2_stairs_only_emissive_fixexp"), 21.f, 0, HallStairs, EDiagLightPreset::AllOn, true, EDiagAction::FixtureOnlyEmissive, 0.f, true, FLinearColor::Black, TEXT("SM_Lamp_E3")});
            D.Cases.Add({TEXT("S2_stairs_only_pointlight_fixexp"), 21.f, 0, HallStairs, EDiagLightPreset::AllOn, true, EDiagAction::FixtureOnlyPointLight, 0.f, true, FLinearColor::Black, TEXT("SM_Lamp_E3")});
            D.Cases.Add({TEXT("S2_stairs_baseline_defexp"), 21.f, 0, HallStairs, EDiagLightPreset::AllOn, false, EDiagAction::None});
        }
        else if (D.Stage == 3)
        {
            // Stage 3: targeted supplements requested after Codex review
            // 1) Correct target BP_Lamp_E2_ON_2 emissive vs real point light separation (HallStairs, 21:00 clear)
            D.Cases.Add({TEXT("S3_bp_e2_baseline_fixexp"), 21.f, 0, HallStairs, EDiagLightPreset::AllOn, true, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT("BP_Lamp_E2_ON_2")});
            D.Cases.Add({TEXT("S3_bp_e2_only_emissive_fixexp"), 21.f, 0, HallStairs, EDiagLightPreset::AllOn, true, EDiagAction::FixtureOnlyEmissive, 0.f, true, FLinearColor::Black, TEXT("BP_Lamp_E2_ON_2")});
            D.Cases.Add({TEXT("S3_bp_e2_only_pointlight_fixexp"), 21.f, 0, HallStairs, EDiagLightPreset::AllOn, true, EDiagAction::FixtureOnlyPointLight, 0.f, true, FLinearColor::Black, TEXT("BP_Lamp_E2_ON_2")});
            D.Cases.Add({TEXT("S3_bp_e2_emissive_0p35_fixexp"), 21.f, 0, HallStairs, EDiagLightPreset::AllOn, true, EDiagAction::FixtureEmissivePower, 0.35f, true, FLinearColor::Black, TEXT("BP_Lamp_E2_ON_2")});
            D.Cases.Add({TEXT("S3_bp_e2_baseline_defexp"), 21.f, 0, HallStairs, EDiagLightPreset::AllOn, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT("BP_Lamp_E2_ON_2")});

            // 2) Neutral night SkyLightColor: first ONLY change SkyLightColor (keep Intensity=0.08, bBlack=true),
            //    then independently test neutral color at Intensity=0.5 and 1.5, paired outdoor + indoor all-off.
            const FLinearColor NeutralSky(0.90f, 0.94f, 1.00f);
            D.Cases.Add({TEXT("S3_skycol_only_rear_21_clear"), 21.f, 0, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyColor, 0.f, true, FLinearColor::Black, TEXT(""), NeutralSky});
            D.Cases.Add({TEXT("S3_skycol_only_rear_21_rain"), 21.f, 3, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyColor, 0.f, true, FLinearColor::Black, TEXT(""), NeutralSky});
            D.Cases.Add({TEXT("S3_skycol_only_hall_alloff"), 21.f, 0, HallSconce, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyColor, 0.f, true, FLinearColor::Black, TEXT(""), NeutralSky});
            D.Cases.Add({TEXT("S3_skycol_only_master_alloff"), 21.f, 0, MasterBed, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyColor, 0.f, true, FLinearColor::Black, TEXT(""), NeutralSky});

            D.Cases.Add({TEXT("S3_neutral_int0p5_rear_21_clear"), 21.f, 0, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyColorAndIntensity, 0.5f, true, FLinearColor::Black, TEXT(""), NeutralSky});
            D.Cases.Add({TEXT("S3_neutral_int0p5_rear_21_rain"), 21.f, 3, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyColorAndIntensity, 0.5f, true, FLinearColor::Black, TEXT(""), NeutralSky});
            D.Cases.Add({TEXT("S3_neutral_int0p5_hall_alloff"), 21.f, 0, HallSconce, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyColorAndIntensity, 0.5f, true, FLinearColor::Black, TEXT(""), NeutralSky});
            D.Cases.Add({TEXT("S3_neutral_int0p5_master_alloff"), 21.f, 0, MasterBed, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyColorAndIntensity, 0.5f, true, FLinearColor::Black, TEXT(""), NeutralSky});

            D.Cases.Add({TEXT("S3_neutral_int1p5_rear_21_clear"), 21.f, 0, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyColorAndIntensity, 1.5f, true, FLinearColor::Black, TEXT(""), NeutralSky});
            D.Cases.Add({TEXT("S3_neutral_int1p5_rear_21_rain"), 21.f, 3, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyColorAndIntensity, 1.5f, true, FLinearColor::Black, TEXT(""), NeutralSky});
            D.Cases.Add({TEXT("S3_neutral_int1p5_hall_alloff"), 21.f, 0, HallSconce, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyColorAndIntensity, 1.5f, true, FLinearColor::Black, TEXT(""), NeutralSky});
            D.Cases.Add({TEXT("S3_neutral_int1p5_master_alloff"), 21.f, 0, MasterBed, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyColorAndIntensity, 1.5f, true, FLinearColor::Black, TEXT(""), NeutralSky});

            // 3) Truly active LowerHemisphereColor: bLowerHemisphereIsBlack=true (SolidColor mode) with dim neutral colors,
            //    keeping baseline Sky->Intensity=0.08 & baseline Sky->LightColor, paired outdoor + indoor all-off.
            const FLinearColor Lower05(0.05f, 0.05f, 0.05f);
            const FLinearColor Lower20(0.20f, 0.20f, 0.20f);
            const FLinearColor Lower15(0.15f, 0.15f, 0.15f);
            D.Cases.Add({TEXT("S3_lower_true_0p05_rear_21_clear"), 21.f, 0, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyLower, 0.f, true, Lower05});
            D.Cases.Add({TEXT("S3_lower_true_0p05_rear_21_rain"), 21.f, 3, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyLower, 0.f, true, Lower05});
            D.Cases.Add({TEXT("S3_lower_true_0p05_hall_alloff"), 21.f, 0, HallSconce, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyLower, 0.f, true, Lower05});
            D.Cases.Add({TEXT("S3_lower_true_0p05_master_alloff"), 21.f, 0, MasterBed, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyLower, 0.f, true, Lower05});

            D.Cases.Add({TEXT("S3_lower_true_0p20_rear_21_clear"), 21.f, 0, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyLower, 0.f, true, Lower20});
            D.Cases.Add({TEXT("S3_lower_true_0p20_rear_21_rain"), 21.f, 3, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyLower, 0.f, true, Lower20});
            D.Cases.Add({TEXT("S3_lower_true_0p20_hall_alloff"), 21.f, 0, HallSconce, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyLower, 0.f, true, Lower20});
            D.Cases.Add({TEXT("S3_lower_true_0p20_master_alloff"), 21.f, 0, MasterBed, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyLower, 0.f, true, Lower20});

            // Combined neutral SkyLightColor + bLowerHemisphereIsBlack=true + Lower=0.15 at baseline Intensity=0.08
            D.Cases.Add({TEXT("S3_lower_true_0p15_neutralcol_rear_21_rain"), 21.f, 3, RearCorner, EDiagLightPreset::AllOn, true, EDiagAction::ProbeSkyColorAndLower, 0.f, true, Lower15, TEXT(""), NeutralSky});
            D.Cases.Add({TEXT("S3_lower_true_0p15_neutralcol_hall_alloff"), 21.f, 0, HallSconce, EDiagLightPreset::AllOff, true, EDiagAction::ProbeSkyColorAndLower, 0.f, true, Lower15, TEXT(""), NeutralSky});
        }
        else
        {
            // Stage 4: Round-1 before/after visual verification under normal default auto-exposure (AEM_Histogram)
            const FDiagView FrontGable{TEXT("front_gable"), FVector(-2820.f, 11420.f, 220.f), FVector(-2050.f, 10680.f, 380.f)};
            const FDiagView ChildRoom{TEXT("child_room"), FVector(-1792.f, 9120.f, 413.f), FVector(-1885.f, 9220.f, 460.f)};
            const FDiagView StudyRoom{TEXT("study_room"), FVector(-1892.f, 10300.f, 413.f), FVector(-1760.f, 10644.f, 430.f)};
            const FDiagView Bath2F{TEXT("bath_2f"), FVector(-2395.f, 9620.f, 413.f), FVector(-2170.f, 9610.f, 465.f)};
            const FDiagView DiningRoom{TEXT("dining_room"), FVector(-2180.f, 10360.f, 150.f), FVector(-2410.f, 10594.f, 235.f)};
            const FDiagView MasterBedSide{TEXT("master_bedside"), FVector(-2180.f, 9380.f, 413.f), FVector(-2439.f, 9350.f, 405.f)};

            // 1) 4 user night views (21:00 clear) + front gable check
            D.Cases.Add({TEXT("C4_21_clear_rear_corner"), 21.f, 0, RearCorner, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("C4_21_clear_rear_straight"), 21.f, 0, RearStraight, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("C4_21_clear_hall2f_sconce"), 21.f, 0, HallSconce, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("C4_21_clear_hall2f_stairs"), 21.f, 0, HallStairs, EDiagLightPreset::AllOn, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT("BP_Lamp_E2_ON_2")});
            D.Cases.Add({TEXT("C4_21_clear_front_gable"), 21.f, 0, FrontGable, EDiagLightPreset::AllOn, false});

            // 2) Clear & Rain at 21:00 & 00:00
            D.Cases.Add({TEXT("C4_21_rain_rear_corner"), 21.f, 3, RearCorner, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("C4_21_rain_rear_straight"), 21.f, 3, RearStraight, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("C4_00_clear_rear_corner"), 0.f, 0, RearCorner, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("C4_00_rain_rear_corner"), 0.f, 3, RearCorner, EDiagLightPreset::AllOn, false});

            // 3) Dusk & Dawn continuous transition (clear, rear_corner)
            D.Cases.Add({TEXT("C4_17p75_clear_dusk_rear"), 17.75f, 0, RearCorner, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("C4_18p25_clear_twilight_rear"), 18.25f, 0, RearCorner, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("C4_19p00_clear_earlynight_rear"), 19.0f, 0, RearCorner, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("C4_05p50_clear_predawn_rear"), 5.5f, 0, RearCorner, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("C4_06p25_clear_dawn_rear"), 6.25f, 0, RearCorner, EDiagLightPreset::AllOn, false});

            // 4) Hallway dim 35%, hallway OFF, all rooms OFF (21:00 clear)
            D.Cases.Add({TEXT("C4_hall_dim35_stairs"), 21.f, 0, HallStairs, EDiagLightPreset::HallDim35, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT("BP_Lamp_E2_ON_2")});
            D.Cases.Add({TEXT("C4_hall_off_stairs"), 21.f, 0, HallStairs, EDiagLightPreset::HallOff, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT("BP_Lamp_E2_ON_2")});
            D.Cases.Add({TEXT("C4_hall_off_sconce"), 21.f, 0, HallSconce, EDiagLightPreset::HallOff, false});
            D.Cases.Add({TEXT("C4_alloff_stairs"), 21.f, 0, HallStairs, EDiagLightPreset::AllOff, false});
            D.Cases.Add({TEXT("C4_alloff_sconce"), 21.f, 0, HallSconce, EDiagLightPreset::AllOff, false});
            D.Cases.Add({TEXT("C4_alloff_master"), 21.f, 0, MasterBed, EDiagLightPreset::AllOff, false});
            D.Cases.Add({TEXT("C4_alloff_study"), 21.f, 0, StudyRoom, EDiagLightPreset::AllOff, false});

            // 5) Adjacent lights-OFF rooms while Room 8 is 100% ON (bleed check)
            D.Cases.Add({TEXT("C4_adj_master_off"), 21.f, 0, MasterBed, EDiagLightPreset::SingleRoomOff, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT(""), FLinearColor::White, 1});
            D.Cases.Add({TEXT("C4_adj_child_off"), 21.f, 0, ChildRoom, EDiagLightPreset::SingleRoomOff, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT(""), FLinearColor::White, 3});
            D.Cases.Add({TEXT("C4_adj_study_off"), 21.f, 0, StudyRoom, EDiagLightPreset::SingleRoomOff, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT(""), FLinearColor::White, 4});
            D.Cases.Add({TEXT("C4_adj_bath2f_off"), 21.f, 0, Bath2F, EDiagLightPreset::SingleRoomOff, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT(""), FLinearColor::White, 6});

            // 6) Other MI_Lamp_E1_Illum fixtures regression (21:00 clear, all ON)
            D.Cases.Add({TEXT("C4_e1lamp_master_bedside"), 21.f, 0, MasterBedSide, EDiagLightPreset::AllOn, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT("BP_Lamp_C2_ON_2")});
            D.Cases.Add({TEXT("C4_e1lamp_child_sconce"), 21.f, 0, ChildRoom, EDiagLightPreset::AllOn, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT("BP_Lamp_E2_ON2_5")});
            D.Cases.Add({TEXT("C4_e1lamp_dining_sconce"), 21.f, 0, DiningRoom, EDiagLightPreset::AllOn, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT("BP_Lamp_E1_ON_2")});
            D.Cases.Add({TEXT("C4_e1lamp_bath2f_sconce"), 21.f, 0, Bath2F, EDiagLightPreset::AllOn, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT("SM_Lamp_E4")});
        }
        if (D.Stage == 5)
        {
            D.Cases.Empty();
            // Stage 5: Exact 2F corridor framed paintings reproduction (COURSEWORK_NAV 3, 00:00)
            // comparing 100%, 35%, corridor OFF, and all-rooms OFF under identical time/weather/view.
            const FDiagView CorridorPaintings{TEXT("corridor_paintings"), FVector(-2190.f, 10070.f, 413.f), FVector(-2030.f, 10152.f, 485.f)};
            // WeatherKind=2 matches manual_visual.log (WEATHER_AUTOMATIC from=1 to=2); also check clear (0).
            D.Cases.Add({TEXT("S5_00_overcast_paintings_100pct"), 0.f, 2, CorridorPaintings, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("S5_00_overcast_paintings_35pct"), 0.f, 2, CorridorPaintings, EDiagLightPreset::HallDim35, false});
            D.Cases.Add({TEXT("S5_00_overcast_paintings_halloff"), 0.f, 2, CorridorPaintings, EDiagLightPreset::HallOff, false});
            D.Cases.Add({TEXT("S5_00_overcast_paintings_alloff"), 0.f, 2, CorridorPaintings, EDiagLightPreset::AllOff, false});
            D.Cases.Add({TEXT("S5_00_overcast_paintings_alloff_noreflenv"), 0.f, 2, CorridorPaintings, EDiagLightPreset::AllOff, false, EDiagAction::NoReflectionEnv});
            D.Cases.Add({TEXT("S5_00_overcast_paintings_alloff_noskylight"), 0.f, 2, CorridorPaintings, EDiagLightPreset::AllOff, false, EDiagAction::NoSkyLight});
            D.Cases.Add({TEXT("S5_00_clear_paintings_100pct"), 0.f, 0, CorridorPaintings, EDiagLightPreset::AllOn, false});
            D.Cases.Add({TEXT("S5_00_clear_paintings_35pct"), 0.f, 0, CorridorPaintings, EDiagLightPreset::HallDim35, false});
            D.Cases.Add({TEXT("S5_00_clear_paintings_halloff"), 0.f, 0, CorridorPaintings, EDiagLightPreset::HallOff, false});
            D.Cases.Add({TEXT("S5_00_clear_paintings_alloff"), 0.f, 0, CorridorPaintings, EDiagLightPreset::AllOff, false});
        }
        if (D.Stage == 6)
        {
            D.Cases.Empty();
            // Stage 6: Audit ReflectionCapture brightness scaling side-effects at 12:00 day & 00:00 night
            // across corridor paintings, bathroom mirrors, window-side glossy surfaces, and partial smart lighting.
            const FDiagView CorridorPaintings{TEXT("corridor_paintings"), FVector(-2190.f, 10070.f, 413.f), FVector(-2030.f, 10152.f, 485.f)};
            const FDiagView Bath2FMirror{TEXT("bath2f_mirror"), FVector(-2395.f, 9620.f, 413.f), FVector(-2192.f, 9605.f, 472.f)};
            const FDiagView Bath1FMirror{TEXT("bath1f_mirror"), FVector(-1770.f, 10228.f, 150.f), FVector(-1638.f, 10185.f, 200.f)};
            const FDiagView KitchenWindowGloss{TEXT("kitchen_window_gloss"), FVector(-1980.f, 9450.f, 150.f), FVector(-1680.f, 9380.f, 125.f)};
            const FDiagView LivingWindowGloss{TEXT("living_window_gloss"), FVector(-2080.f, 9870.f, 151.5f), FVector(-2380.f, 9940.f, 130.f)};
            const FDiagView StudyWindowDesk{TEXT("study_window_desk"), FVector(-1840.f, 10530.f, 413.f), FVector(-1734.f, 10661.f, 440.f)};

            const FDiagView Views[] = {CorridorPaintings, Bath2FMirror, Bath1FMirror, KitchenWindowGloss, LivingWindowGloss};
            for (const FDiagView& V : Views)
            {
                D.Cases.Add({FString::Printf(TEXT("S6_12_clear_%s_on"), *V.Id), 12.f, 0, V, EDiagLightPreset::AllOn, false});
                D.Cases.Add({FString::Printf(TEXT("S6_12_clear_%s_alloff"), *V.Id), 12.f, 0, V, EDiagLightPreset::AllOff, false});
                D.Cases.Add({FString::Printf(TEXT("S6_00_clear_%s_on"), *V.Id), 0.f, 0, V, EDiagLightPreset::AllOn, false});
                D.Cases.Add({FString::Printf(TEXT("S6_00_clear_%s_alloff"), *V.Id), 0.f, 0, V, EDiagLightPreset::AllOff, false});
            }
            // Partial smart-lighting cases (only subset of fixtures lit)
            D.Cases.Add({TEXT("S6_00_smart_night_single_sconce"), 0.f, 0, CorridorPaintings, EDiagLightPreset::AllOn, false, EDiagAction::SmartNightPartial});
            D.Cases.Add({TEXT("S6_00_smart_night_auto_hall"), 0.f, 0, CorridorPaintings, EDiagLightPreset::AllOn, false, EDiagAction::SmartNightAuto});
            D.Cases.Add({TEXT("S6_00_smart_reading_study"), 0.f, 0, StudyWindowDesk, EDiagLightPreset::AllOn, false, EDiagAction::SmartReadingPartial});
            D.Cases.Add({TEXT("S6_12_smart_reading_study"), 12.f, 0, StudyWindowDesk, EDiagLightPreset::AllOn, false, EDiagAction::SmartReadingPartial});
        }
        if (D.Stage == 7)
        {
            D.Cases.Empty();
            // Stage 7: Continuous reflection transition & 1%->0%->1% discontinuity audit across
            // 12:00/00:00, clear/rain, kitchen metals, living window glass, 2F corridor paintings,
            // 2F bathroom mirror, and intermediate Smart Lighting fades.
            const FDiagView CorridorPaintings{TEXT("corridor_paintings"), FVector(-2190.f, 10070.f, 413.f), FVector(-2030.f, 10152.f, 485.f)};
            const FDiagView Bath2FMirror{TEXT("bath2f_mirror"), FVector(-2395.f, 9620.f, 413.f), FVector(-2192.f, 9605.f, 472.f)};
            const FDiagView KitchenWindowGloss{TEXT("kitchen_window_gloss"), FVector(-1980.f, 9450.f, 150.f), FVector(-1680.f, 9380.f, 125.f)};
            const FDiagView LivingWindowGloss{TEXT("living_window_gloss"), FVector(-2080.f, 9870.f, 151.5f), FVector(-2380.f, 9940.f, 130.f)};
            const FDiagView StudyWindowDesk{TEXT("study_window_desk"), FVector(-1840.f, 10530.f, 413.f), FVector(-1734.f, 10661.f, 440.f)};

            auto AddRoomLevel = [&](const FString& Name, float Hour, int32 WeatherKind, const FDiagView& V, int32 Room, float Level, bool bFixedExp = false)
            {
                D.Cases.Add({Name, Hour, WeatherKind, V, EDiagLightPreset::SingleRoomLevel, bFixedExp, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT(""), FLinearColor::White, Room, Level});
            };

            // A) Kitchen (Room 2) 12:00 Clear continuous slider sweep + 1%->0%->1% return (default auto-exposure)
            struct FStep { const TCHAR* Tag; float Val; };
            const FStep FullSweep[] = {
                {TEXT("100"), 1.00f}, {TEXT("75"), 0.75f}, {TEXT("50"), 0.50f}, {TEXT("25"), 0.25f},
                {TEXT("10"), 0.10f}, {TEXT("05"), 0.05f}, {TEXT("02"), 0.02f}, {TEXT("01"), 0.01f},
                {TEXT("00"), 0.00f}, {TEXT("01_ret"), 0.01f}
            };
            for (const FStep& S : FullSweep)
            {
                AddRoomLevel(FString::Printf(TEXT("S7_12_clear_kitchen_%s"), S.Tag), 12.f, 0, KitchenWindowGloss, 2, S.Val, false);
            }

            // B) Kitchen 12:00 Clear fixed manual exposure cross-check (rules out eye-adaptation masking)
            const FStep KeySteps[] = {{TEXT("100"), 1.00f}, {TEXT("05"), 0.05f}, {TEXT("01"), 0.01f}, {TEXT("00"), 0.00f}, {TEXT("01_ret"), 0.01f}};
            for (const FStep& S : KeySteps)
            {
                AddRoomLevel(FString::Printf(TEXT("S7_12_clear_kitchen_fixexp_%s"), S.Tag), 12.f, 0, KitchenWindowGloss, 2, S.Val, true);
            }

            // C & D) Kitchen 12:00 Rain, 00:00 Clear, 00:00 Rain
            for (const FStep& S : KeySteps)
            {
                AddRoomLevel(FString::Printf(TEXT("S7_12_rain_kitchen_%s"), S.Tag), 12.f, 3, KitchenWindowGloss, 2, S.Val, false);
            }
            for (const FStep& S : KeySteps)
            {
                AddRoomLevel(FString::Printf(TEXT("S7_00_clear_kitchen_%s"), S.Tag), 0.f, 0, KitchenWindowGloss, 2, S.Val, false);
            }
            for (const FStep& S : KeySteps)
            {
                AddRoomLevel(FString::Printf(TEXT("S7_00_rain_kitchen_%s"), S.Tag), 0.f, 3, KitchenWindowGloss, 2, S.Val, false);
            }

            // E) Living Room window-side glass & coffee table (Room 0)
            for (const FStep& S : KeySteps)
            {
                AddRoomLevel(FString::Printf(TEXT("S7_12_clear_living_%s"), S.Tag), 12.f, 0, LivingWindowGloss, 0, S.Val, false);
            }
            AddRoomLevel(TEXT("S7_12_rain_living_100"), 12.f, 3, LivingWindowGloss, 0, 1.00f);
            AddRoomLevel(TEXT("S7_12_rain_living_01"), 12.f, 3, LivingWindowGloss, 0, 0.01f);
            AddRoomLevel(TEXT("S7_12_rain_living_00"), 12.f, 3, LivingWindowGloss, 0, 0.00f);
            AddRoomLevel(TEXT("S7_00_clear_living_100"), 0.f, 0, LivingWindowGloss, 0, 1.00f);
            AddRoomLevel(TEXT("S7_00_clear_living_01"), 0.f, 0, LivingWindowGloss, 0, 0.01f);
            AddRoomLevel(TEXT("S7_00_clear_living_00"), 0.f, 0, LivingWindowGloss, 0, 0.00f);

            // F) 2F Corridor framed paintings SM_Photo_A3_11 (Room 8)
            for (const FStep& S : KeySteps)
            {
                AddRoomLevel(FString::Printf(TEXT("S7_00_clear_corridor_%s"), S.Tag), 0.f, 0, CorridorPaintings, 8, S.Val, false);
            }
            D.Cases.Add({TEXT("S7_00_clear_corridor_alloff"), 0.f, 0, CorridorPaintings, EDiagLightPreset::AllOff, false, EDiagAction::None, 0.f, true, FLinearColor::Black, TEXT(""), FLinearColor::White, 8, 0.f});
            AddRoomLevel(TEXT("S7_00_rain_corridor_100"), 0.f, 3, CorridorPaintings, 8, 1.00f);
            AddRoomLevel(TEXT("S7_00_rain_corridor_00"), 0.f, 3, CorridorPaintings, 8, 0.00f);
            AddRoomLevel(TEXT("S7_12_clear_corridor_100"), 12.f, 0, CorridorPaintings, 8, 1.00f);
            AddRoomLevel(TEXT("S7_12_clear_corridor_01"), 12.f, 0, CorridorPaintings, 8, 0.01f);
            AddRoomLevel(TEXT("S7_12_clear_corridor_00"), 12.f, 0, CorridorPaintings, 8, 0.00f);
            AddRoomLevel(TEXT("S7_12_rain_corridor_100"), 12.f, 3, CorridorPaintings, 8, 1.00f);
            AddRoomLevel(TEXT("S7_12_rain_corridor_00"), 12.f, 3, CorridorPaintings, 8, 0.00f);

            // G) 2F Bathroom mirror BP_Mirror_A1_3 (Room 6)
            for (const FStep& S : KeySteps)
            {
                AddRoomLevel(FString::Printf(TEXT("S7_12_clear_bath2f_%s"), S.Tag), 12.f, 0, Bath2FMirror, 6, S.Val, false);
            }
            AddRoomLevel(TEXT("S7_12_rain_bath2f_100"), 12.f, 3, Bath2FMirror, 6, 1.00f);
            AddRoomLevel(TEXT("S7_12_rain_bath2f_00"), 12.f, 3, Bath2FMirror, 6, 0.00f);
            AddRoomLevel(TEXT("S7_00_clear_bath2f_100"), 0.f, 0, Bath2FMirror, 6, 1.00f);
            AddRoomLevel(TEXT("S7_00_clear_bath2f_01"), 0.f, 0, Bath2FMirror, 6, 0.01f);
            AddRoomLevel(TEXT("S7_00_clear_bath2f_00"), 0.f, 0, Bath2FMirror, 6, 0.00f);

            // H) Smart Lighting continuous intermediate fade steps (frozen at exact simulated fade elapsed)
            const float SmartFadeTimes[] = {0.40f, 0.90f, 1.40f, 2.50f};
            for (float T : SmartFadeTimes)
            {
                D.Cases.Add({FString::Printf(TEXT("S7_00_smart_fade_kitchen_t%03d"), FMath::RoundToInt(T * 100)), 0.f, 0, KitchenWindowGloss, EDiagLightPreset::AllOn, false, EDiagAction::SmartFadeStep, T, true, FLinearColor::Black, TEXT(""), FLinearColor::White, 1, 2.f});
            }
            for (float T : SmartFadeTimes)
            {
                D.Cases.Add({FString::Printf(TEXT("S7_00_smart_fade_corridor_t%03d"), FMath::RoundToInt(T * 100)), 0.f, 0, CorridorPaintings, EDiagLightPreset::AllOn, false, EDiagAction::SmartFadeStep, T, true, FLinearColor::Black, TEXT(""), FLinearColor::White, 1, 8.f});
            }
            D.Cases.Add({TEXT("S7_12_smart_fade_study_t040"), 12.f, 0, StudyWindowDesk, EDiagLightPreset::AllOn, false, EDiagAction::SmartFadeStep, 0.40f, true, FLinearColor::Black, TEXT(""), FLinearColor::White, 2, 4.f});
            D.Cases.Add({TEXT("S7_12_smart_fade_study_t250"), 12.f, 0, StudyWindowDesk, EDiagLightPreset::AllOn, false, EDiagAction::SmartFadeStep, 2.50f, true, FLinearColor::Black, TEXT(""), FLinearColor::White, 2, 4.f});
        }

        D.Index = 0;
        D.Phase = EDiagPhase::SetupCase;
        UE_LOG(LogTemp, Display, TEXT("LIGHTING_DIAG_INIT stage=%d cases=%d outdir=%s"), D.Stage, D.Cases.Num(), *D.OutDir);
        return;
    }

    if (D.Phase == EDiagPhase::SetupCase)
    {
        if (D.Index >= D.Cases.Num())
        {
            D.Phase = EDiagPhase::Finish;
            return;
        }
        const FDiagCase& C = D.Cases[D.Index];

        // Always reset clean baseline before applying this case's single action
        SetShowFlag(TEXT("EyeAdaptation"), true);
        SetShowFlag(TEXT("SkyLighting"), true);
        SetShowFlag(TEXT("DirectionalLights"), true);
        SetShowFlag(TEXT("AmbientOcclusion"), true);
        SetShowFlag(TEXT("DynamicShadows"), true);
        SetShowFlag(TEXT("Lighting"), true);
        SetShowFlag(TEXT("ReflectionEnvironment"), true);
        if (Daylight)
        {
            Daylight->ClearDiagSkyIntensity();
            Daylight->ClearDiagSkyColor();
            Daylight->ClearDiagSkyLowerHemisphere();
        }
        SetSmartLightingScene(0);
        SetTimeFlowing(false);

        // Deterministic weather (reproducible seed, completed blend)
        Weather.Initialize(kDiagWeatherSeed, false);
        Weather.Choose(C.WeatherKind, true);
        Weather.Advance(11.0, 0.0, false, false);
        if (Daylight)
        {
            Daylight->SetWeather(Weather.Cover, Weather.Direct(), Weather.Diffuse(), Weather.Daylight());
        }
        SetDaylightHour(C.Hour);
        if (Daylight) Daylight->Snap(C.Hour);

        // Room lighting preset
        ApplyLightPreset(C.LightPreset, C.SingleOffRoom, C.SingleRoomLevel);

        // Exposure mode (ONE verifiable manual exposure method vs default auto-exposure)
        if (C.bFixedExposure)
        {
            if (auto* Vol = D.FixedExpVolume.Get()) Vol->BlendWeight = 1.f;
            SetMethodOverride(3); // AEM_Manual
        }
        else
        {
            if (auto* Vol = D.FixedExpVolume.Get()) Vol->BlendWeight = 0.f;
            SetMethodOverride(-1); // No override (default PostProcessVolume_2 / Daylight)
        }

        // Camera placement
        Player->SetActorLocation(C.View.Position, false, nullptr, ETeleportType::TeleportPhysics);
        PC->SetControlRotation((C.View.Focus - Player->GetPawnViewLocation()).Rotation());
        PC->PlayerCameraManager->UpdateCamera(0.f);

        // Apply single isolated action (if any)
        if (C.Action == EDiagAction::NoSkyLight) SetShowFlag(TEXT("SkyLighting"), false);
        else if (C.Action == EDiagAction::NoDirectional) SetShowFlag(TEXT("DirectionalLights"), false);
        else if (C.Action == EDiagAction::NoAO) SetShowFlag(TEXT("AmbientOcclusion"), false);
        else if (C.Action == EDiagAction::NoShadows) SetShowFlag(TEXT("DynamicShadows"), false);
        else if (C.Action == EDiagAction::Unlit) SetShowFlag(TEXT("Lighting"), false);
        else if (C.Action == EDiagAction::NoReflectionEnv) SetShowFlag(TEXT("ReflectionEnvironment"), false);
        else if (C.Action == EDiagAction::ProbeSkyIntensity && Daylight)
        {
            Daylight->SetDiagSkyIntensity(C.ProbeFloat);
        }
        else if (C.Action == EDiagAction::ProbeSkyColor && Daylight)
        {
            Daylight->SetDiagSkyColor(C.ProbeSkyColor);
        }
        else if (C.Action == EDiagAction::ProbeSkyColorAndIntensity && Daylight)
        {
            Daylight->SetDiagSkyColor(C.ProbeSkyColor);
            Daylight->SetDiagSkyIntensity(C.ProbeFloat);
        }
        else if (C.Action == EDiagAction::ProbeSkyLower && Daylight)
        {
            Daylight->SetDiagSkyLowerHemisphere(C.bProbeLowerBlack, C.ProbeLowerColor);
        }
        else if (C.Action == EDiagAction::ProbeSkyColorAndLower && Daylight)
        {
            Daylight->SetDiagSkyColor(C.ProbeSkyColor);
            Daylight->SetDiagSkyLowerHemisphere(C.bProbeLowerBlack, C.ProbeLowerColor);
        }
        else if (C.Action == EDiagAction::FixtureOnlyEmissive)
        {
            for (const auto& L : ControlledLights)
            {
                if (L.Component.IsValid() && L.Component->GetOwner() && L.Component->GetOwner()->GetName() == C.TargetFixture)
                {
                    L.Component->SetIntensity(0.f);
                    L.Component->SetVisibility(false);
                }
            }
        }
        else if (C.Action == EDiagAction::FixtureOnlyPointLight)
        {
            for (const auto& G : ControlledGlows)
            {
                if (G.Mesh.IsValid() && G.Mesh->GetOwner() && G.Mesh->GetOwner()->GetName() == C.TargetFixture && G.Material.IsValid())
                {
                    G.Material->SetScalarParameterValue(G.Parameter, 0.f);
                }
            }
        }
        else if (C.Action == EDiagAction::FixtureEmissivePower)
        {
            D.SavedEmissivePowers.Empty();
            for (const auto& G : ControlledGlows)
            {
                if (G.Mesh.IsValid() && G.Mesh->GetOwner() && G.Mesh->GetOwner()->GetName() == C.TargetFixture && G.Material.IsValid())
                {
                    float OldVal = 1.277f;
                    G.Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("EmmisivePower")), OldVal);
                    D.SavedEmissivePowers.Add({G.Material, OldVal});
                    G.Material->SetScalarParameterValue(TEXT("EmmisivePower"), C.ProbeFloat);
                }
            }
        }
        else if (C.Action == EDiagAction::SmartNightPartial)
        {
            SetSmartLightingScene(1);
            SetSmartFixtureManual(FName(TEXT("BP_Lamp_E2_ON_2")), 1.f);
            TickSmartLighting(5.f);
        }
        else if (C.Action == EDiagAction::SmartNightAuto)
        {
            SetSmartLightingScene(1);
            TickSmartLighting(5.f);
        }
        else if (C.Action == EDiagAction::SmartReadingPartial)
        {
            SetSmartLightingScene(2);
            TickSmartLighting(5.f);
        }
        else if (C.Action == EDiagAction::SmartFadeStep)
        {
            const int32 Scene = FMath::Clamp(C.SingleOffRoom, 1, 2);
            SetSmartLightingScene(Scene);
            const int32 Steps = FMath::Max(1, FMath::RoundToInt(C.ProbeFloat / 0.05f));
            for (int32 S = 0; S < Steps; ++S)
            {
                TickSmartLighting(0.05f);
            }
            // Freeze all fixture levels at this exact intermediate fade timestamp
            // so TAA/AE settle cleanly without advancing the fade to completion.
            TArray<TPair<FName, float>> Snapshot;
            for (const auto& Pair : SmartFixtures)
            {
                Snapshot.Add({Pair.Key, Pair.Value.Level});
            }
            for (const auto& Pair : Snapshot)
            {
                SetSmartFixtureManual(Pair.Key, Pair.Value);
            }
        }

        D.EnteredAt = Now;
        D.EnteredFrame = GFrameCounter;
        D.Phase = EDiagPhase::WaitSettle;
        return;
    }

    if (D.Phase == EDiagPhase::WaitSettle)
    {
        const FDiagCase& C = D.Cases[D.Index];
        const double Elapsed = Now - D.EnteredAt;
        const uint64 Frames = GFrameCounter - D.EnteredFrame;

        // Re-assert camera each settle tick so physics/movement never drifts
        Player->SetActorLocation(C.View.Position, false, nullptr, ETeleportType::TeleportPhysics);
        PC->SetControlRotation((C.View.Focus - Player->GetPawnViewLocation()).Rotation());
        PC->PlayerCameraManager->UpdateCamera(0.f);

        const FVector CamLoc = PC->PlayerCameraManager->GetCameraLocation();
        const FRotator CamRot = PC->PlayerCameraManager->GetCameraRotation();
        const FEffectiveExposureSnapshot Exp = InspectEffectiveExposure(World, CamLoc);

        const bool bTimeMinMet = Elapsed >= (D.Stage == 7 ? 1.8 : 3.2) && Frames >= (D.Stage == 7 ? 20 : 35);
        const bool bCoverGone = !bStartupCover && PC->PlayerCameraManager->FadeAmount <= 0.001f;
        const bool bDaylightReady = Daylight && Daylight->IsActive()
            && Daylight->GetPreviewWeight() >= 0.999f
            && Daylight->IsAtmosphereVisible()
            && FMath::IsNearlyEqual(Daylight->GetRenderedHour(), C.Hour, 0.01f);
        const bool bWeatherReady = Weather.Kind == C.WeatherKind
            && !Weather.Automatic
            && Weather.BlendAge >= 9.99
            && Daylight && FMath::IsNearlyEqual(Daylight->GetWeatherCover(), Weather.Cover, 0.01f);
        const bool bSmartAction = (C.Action == EDiagAction::SmartNightPartial || C.Action == EDiagAction::SmartNightAuto || C.Action == EDiagAction::SmartReadingPartial || C.Action == EDiagAction::SmartFadeStep);
        const bool bModeReady = (bSmartAction ? (SmartLightingScene != 0) : (SmartLightingScene == 0)) && !Clock.bRunning;
        const bool bLightsReady = bSmartAction ? true : VerifyLightPreset(C.LightPreset, C.SingleOffRoom, C.SingleRoomLevel);
        const bool bExpReady = Exp.ShowFlagEyeAdaptation == 1
            && Exp.MethodOverrideCVar == (C.bFixedExposure ? 3 : -1)
            && (!C.bFixedExposure || (Exp.EffectiveMethod == int32(EAutoExposureMethod::AEM_Manual)
                && !Exp.bApplyPhysicalCamera
                && FMath::IsNearlyEqual(Exp.EffectiveBias, kDiagFixedManualBias, 0.01f)));

        if (!bTimeMinMet || !bCoverGone || !bDaylightReady || !bWeatherReady || !bModeReady || !bLightsReady || !bExpReady)
        {
            if (Elapsed > 20.0)
            {
                const FString FailRec = FString::Printf(
                    TEXT("{\"case\":\"%s\",\"passed\":false,\"status\":\"settle_timeout\",\"elapsed\":%.2f,\"frames\":%llu,\"gates\":{\"time_min\":%s,\"cover_gone\":%s,\"daylight_ready\":%s,\"weather_ready\":%s,\"mode_ready\":%s,\"lights_ready\":%s,\"exp_ready\":%s}}"),
                    *EscapeJson(C.Name), Elapsed, Frames,
                    bTimeMinMet ? TEXT("true") : TEXT("false"),
                    bCoverGone ? TEXT("true") : TEXT("false"),
                    bDaylightReady ? TEXT("true") : TEXT("false"),
                    bWeatherReady ? TEXT("true") : TEXT("false"),
                    bModeReady ? TEXT("true") : TEXT("false"),
                    bLightsReady ? TEXT("true") : TEXT("false"),
                    bExpReady ? TEXT("true") : TEXT("false"));
                D.Records.Add(FailRec);
                UE_LOG(LogTemp, Error, TEXT("LIGHTING_DIAG_FAIL %s"), *FailRec);
                RestoreCaseAction(C);
                ++D.Index;
                D.Phase = EDiagPhase::SetupCase;
            }
            return;
        }

        // All settle gates satisfied: audit fixture match (zero match MUST fail) and capture snapshot
        int32 MatchedLights = 0, MatchedGlows = 0;
        bool bLightsZero = false, bGlowsZero = false, bEmissiveMatch = false;
        const FString FixtureAuditJson = BuildFixtureAudit(C.TargetFixture, MatchedLights, MatchedGlows, bLightsZero, bGlowsZero, bEmissiveMatch, C.ProbeFloat);
        const bool bIsFixtureAction = (C.Action == EDiagAction::FixtureOnlyEmissive || C.Action == EDiagAction::FixtureOnlyPointLight || C.Action == EDiagAction::FixtureEmissivePower);
        if (bIsFixtureAction)
        {
            const bool bZeroMatch = (MatchedLights == 0 || MatchedGlows == 0);
            const bool bStateMismatch = (C.Action == EDiagAction::FixtureOnlyEmissive && (!bLightsZero || bGlowsZero))
                || (C.Action == EDiagAction::FixtureOnlyPointLight && (bLightsZero || !bGlowsZero))
                || (C.Action == EDiagAction::FixtureEmissivePower && (bLightsZero || bGlowsZero || !bEmissiveMatch));
            if (bZeroMatch || bStateMismatch)
            {
                const FString FailRec = FString::Printf(
                    TEXT("{\"case\":\"%s\",\"passed\":false,\"status\":\"%s\",\"fixture_audit\":%s}"),
                    *EscapeJson(C.Name),
                    bZeroMatch ? TEXT("zero_fixture_match") : TEXT("fixture_readback_mismatch"),
                    *FixtureAuditJson);
                D.Records.Add(FailRec);
                UE_LOG(LogTemp, Error, TEXT("LIGHTING_DIAG_FAIL %s"), *FailRec);
                RestoreCaseAction(C);
                ++D.Index;
                D.Phase = EDiagPhase::SetupCase;
                return;
            }
        }

        const FVector MoonDir = Daylight->GetMoonDirection();
        const FLinearColor LowerCol = Daylight->GetSkyLowerHemisphereColor();
        const FLinearColor SkyCol = Daylight->GetSkyLightColor();
        D.PendingShotPath = D.OutDir / (C.Name + TEXT(".png"));
        if (IFileManager::Get().FileExists(*D.PendingShotPath))
        {
            IFileManager::Get().Delete(*D.PendingShotPath);
        }

        const int32 AuditRoom = (C.Action == EDiagAction::SmartFadeStep) ? FMath::RoundToInt(C.SingleRoomLevel) : C.SingleOffRoom;
        TArray<FString> ReflRows;
        for (const auto& Entry : ControlledReflections)
        {
            if (AuditRoom >= 0 && Entry.Room != AuditRoom) continue;
            if (!Entry.Component.IsValid()) continue;
            const FString OwnerName = Entry.Component->GetOwner() ? Entry.Component->GetOwner()->GetName() : TEXT("unknown");
            ReflRows.Add(FString::Printf(
                TEXT("{\"actor\":\"%s\",\"room\":%d,\"day_floor\":%.3f,\"applied_factor\":%.4f,\"brightness\":%.4f,\"visible\":%s}"),
                *EscapeJson(OwnerName), Entry.Room, Entry.DayFloor, Entry.AppliedFactor,
                Entry.Component->Brightness, Entry.Component->IsVisible() ? TEXT("true") : TEXT("false")));
        }
        const float AuditRoomLevel = (AuditRoom >= 0 && AuditRoom < CourseworkRooms::Count)
            ? (IsRoomLightOn(AuditRoom) ? GetRoomBrightness(AuditRoom) : 0.f) : -1.f;
        const FString ReflAuditJson = FString::Printf(
            TEXT("{\"audit_room\":%d,\"room_level\":%.4f,\"day_env_blend\":%.4f,\"captures\":[%s]}"),
            AuditRoom, AuditRoomLevel, GetDaylightReflectionBlend(), *FString::Join(ReflRows, TEXT(",")));

        D.bCallbackFired = false;
        D.ShotRequestedAt = Now;
        D.ShotRequestedFrame = GFrameCounter;
        D.PendingPreShotJson = FString::Printf(
            TEXT("\"case\":\"%s\",\"file\":\"%s\",\"hour_target\":%.2f,\"hour_rendered\":%.4f,\"preview_weight\":%.3f,\"atmosphere_visible\":%s,\"weather_kind\":%d,\"weather_cover\":%.4f,\"weather_rain\":%.4f,\"weather_seed\":%d,\"weather_auto\":%s,\"clock_running\":%s,\"smart_scene\":%d,\"startup_cover\":%s,\"fade_amount\":%.4f,\"settle_elapsed_s\":%.3f,\"settle_frames\":%llu,\"request_frame\":%llu,\"camera\":{\"loc\":[%.1f,%.1f,%.1f],\"rot\":[%.2f,%.2f,%.2f]},\"moon\":{\"intensity\":%.4f,\"dir\":[%.4f,%.4f,%.4f]},\"sky\":{\"intensity\":%.4f,\"light_color\":[%.3f,%.3f,%.3f],\"realtime_capture\":%s,\"lower_black\":%s,\"lower_color\":[%.3f,%.3f,%.3f]},\"fixture_audit\":%s,\"reflection_audit\":%s,\"exposure\":{\"requested_fixed\":%s,\"showflag_eye_adaptation\":%d,\"method_override_cvar\":%d,\"extend_luminance_range\":%d,\"active_volumes\":%d,\"winning_method_vol\":\"%s\",\"winning_method_priority\":%.1f,\"effective_method\":\"%s\",\"apply_physical_camera\":%s,\"winning_bias_vol\":\"%s\",\"effective_bias\":%.3f,\"effective_min_brightness\":%.4f,\"effective_max_brightness\":%.4f,\"effective_speed_up\":%.2f,\"effective_speed_down\":%.2f,\"local_exp_override\":%s}"),
            *EscapeJson(C.Name), *EscapeJson(D.PendingShotPath),
            C.Hour, Daylight->GetRenderedHour(), Daylight->GetPreviewWeight(),
            Daylight->IsAtmosphereVisible() ? TEXT("true") : TEXT("false"),
            Weather.Kind, Weather.Cover, Weather.Rain, Weather.Seed,
            Weather.Automatic ? TEXT("true") : TEXT("false"),
            Clock.bRunning ? TEXT("true") : TEXT("false"),
            SmartLightingScene,
            bStartupCover ? TEXT("true") : TEXT("false"),
            PC->PlayerCameraManager->FadeAmount,
            Elapsed, Frames, D.ShotRequestedFrame,
            CamLoc.X, CamLoc.Y, CamLoc.Z, CamRot.Pitch, CamRot.Yaw, CamRot.Roll,
            Daylight->GetMoonIntensity(), MoonDir.X, MoonDir.Y, MoonDir.Z,
            Daylight->GetSkyIntensity(),
            SkyCol.R, SkyCol.G, SkyCol.B,
            Daylight->UsesRealtimeSky() ? TEXT("true") : TEXT("false"),
            Daylight->IsSkyLowerHemisphereBlack() ? TEXT("true") : TEXT("false"),
            LowerCol.R, LowerCol.G, LowerCol.B,
            *FixtureAuditJson, *ReflAuditJson,
            C.bFixedExposure ? TEXT("true") : TEXT("false"),
            Exp.ShowFlagEyeAdaptation, Exp.MethodOverrideCVar, Exp.ExtendLuminanceRange,
            Exp.ActiveVolumeCount, *EscapeJson(Exp.WinningMethodVol), Exp.WinningMethodPriority,
            MethodName(Exp.EffectiveMethod),
            Exp.bApplyPhysicalCamera ? TEXT("true") : TEXT("false"),
            *EscapeJson(Exp.WinningBiasVol), Exp.EffectiveBias,
            Exp.EffectiveMinBrightness, Exp.EffectiveMaxBrightness,
            Exp.EffectiveSpeedUp, Exp.EffectiveSpeedDown,
            Exp.bLocalExpOverride ? TEXT("true") : TEXT("false"));

        FScreenshotRequest::RequestScreenshot(D.PendingShotPath, false, false);
        D.Phase = EDiagPhase::WaitShot;
        return;
    }

    if (D.Phase == EDiagPhase::WaitShot)
    {
        const FDiagCase& C = D.Cases[D.Index];
        if (!D.bCallbackFired)
        {
            if (Now - D.ShotRequestedAt > 15.0)
            {
                const FString FailRec = FString::Printf(
                    TEXT("{%s,\"passed\":false,\"status\":\"screenshot_timeout\",\"wait_s\":%.2f}"),
                    *D.PendingPreShotJson, Now - D.ShotRequestedAt);
                D.Records.Add(FailRec);
                UE_LOG(LogTemp, Error, TEXT("LIGHTING_DIAG_FAIL %s"), *FailRec);
                RestoreCaseAction(C);
                ++D.Index;
                D.Phase = EDiagPhase::SetupCase;
            }
            return;
        }

        const int64 FileBytes = IFileManager::Get().FileSize(*D.PendingShotPath);
        const bool bValidFile = FileBytes > 0;
        const FString Rec = FString::Printf(
            TEXT("{%s,\"passed\":%s,\"status\":\"%s\",\"callback_frame\":%llu,\"callback_delay_s\":%.3f,\"file_bytes\":%lld}"),
            *D.PendingPreShotJson,
            bValidFile ? TEXT("true") : TEXT("false"),
            bValidFile ? TEXT("captured") : TEXT("empty_or_missing_file"),
            D.CallbackFrame, D.CallbackAt - D.ShotRequestedAt, FileBytes);
        D.Records.Add(Rec);
        UE_LOG(LogTemp, Display, TEXT("LIGHTING_DIAG_DONE case=%s passed=%d req_frame=%llu cb_frame=%llu bytes=%lld"),
            *C.Name, bValidFile ? 1 : 0, D.ShotRequestedFrame, D.CallbackFrame, FileBytes);

        // Restore any case isolation toggle strictly AFTER screenshot callback finished
        RestoreCaseAction(C);
        ++D.Index;
        D.Phase = EDiagPhase::SetupCase;
        return;
    }

    if (D.Phase == EDiagPhase::Finish)
    {
        if (D.ShotDelegateHandle.IsValid())
        {
            FScreenshotRequest::OnScreenshotRequestProcessed().Remove(D.ShotDelegateHandle);
            D.ShotDelegateHandle.Reset();
        }
        SetMethodOverride(D.SavedMethodOverride);
        SetShowFlag(TEXT("EyeAdaptation"), true);
        SetShowFlag(TEXT("SkyLighting"), true);
        SetShowFlag(TEXT("DirectionalLights"), true);
        SetShowFlag(TEXT("AmbientOcclusion"), true);
        SetShowFlag(TEXT("DynamicShadows"), true);
        SetShowFlag(TEXT("Lighting"), true);
        SetShowFlag(TEXT("ReflectionEnvironment"), true);
        if (Daylight)
        {
            Daylight->ClearDiagSkyIntensity();
            Daylight->ClearDiagSkyColor();
            Daylight->ClearDiagSkyLowerHemisphere();
        }
        if (auto* Vol = D.FixedExpVolume.Get()) Vol->Destroy();

        int32 FixedCases = 0, AutoCases = 0;
        for (const FDiagCase& CaseItem : D.Cases)
        {
            if (CaseItem.bFixedExposure) ++FixedCases;
            else ++AutoCases;
        }
        const TCHAR* FixedMethodText = FixedCases > 0
            ? TEXT("AEM_Manual (r.EyeAdaptation.MethodOverride=3, ShowFlag.EyeAdaptation=1, Priority=1000 Unbound PPV, ApplyPhysicalCamera=false, Bias=+2.0 EV)")
            : TEXT("none (all cases used default auto-exposure AEM_Histogram, method_override_cvar=-1)");
        const FString ExposureSummary = FixedCases == 0
            ? TEXT("default_auto_only (AEM_Histogram, r.EyeAdaptation.MethodOverride=-1)")
            : (AutoCases == 0 ? TEXT("fixed_manual_only (AEM_Manual)") : TEXT("mixed (see per-case requested_fixed and effective_method)"));
        const FString Manifest = FString::Printf(
            TEXT("{\"stage\":%d,\"exposure_summary\":\"%s\",\"fixed_exposure_cases\":%d,\"auto_exposure_cases\":%d,\"fixed_exposure_method\":\"%s\",\"cases\":[\n%s\n]}"),
            D.Stage, *ExposureSummary, FixedCases, AutoCases, FixedMethodText, *FString::Join(D.Records, TEXT(",\n")));
        const FString ReportPath = D.OutDir / TEXT("diag_report.json");
        FFileHelper::SaveStringToFile(Manifest, *ReportPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        UE_LOG(LogTemp, Display, TEXT("LIGHTING_DIAG_COMPLETE stage=%d records=%d report=%s"), D.Stage, D.Records.Num(), *ReportPath);

        D.Cases.Empty();
        D.Records.Empty();
        TestMode.Empty();
        QuitApplication();
    }
}
