#include "CourseworkHUD.h"
#include "CourseworkOverlay.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
    // The furnished house in Demo_01_Night, including its upper floor.
    const FVector HouseCenter(-2050., 9875., 300.);
    constexpr double DefaultDistance = 3550.;
    constexpr double MinDistance = 1850.;
    constexpr double MaxDistance = 4700.;
    constexpr double DefaultPitch = -48.;
    constexpr double TopPitch = -89.;
    constexpr double OrbitSensitivity = .24;
}

void ACourseworkHUD::ToggleOverview()
{
    if (IsOverviewActive())
    {
        LeaveOverview();
        return;
    }

    if (bStartupCover || (PanelMode != 0 && PanelMode != 5)) return;
    if (IsSafetyDrillRunning())
    {
        if (PanelMode == 0) ShowToast(TEXT("演练结束后可查看住宅总览"));
        return;
    }

    auto* Controller = GetOwningPlayerController();
    auto* Pawn = Controller ? Controller->GetPawn() : nullptr;
    if (!Pawn || !Controller->PlayerCameraManager) return;

    FActorSpawnParameters SpawnParameters;
    SpawnParameters.ObjectFlags |= RF_Transient;
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Camera = GetWorld()->SpawnActor<ACameraActor>(HouseCenter, FRotator::ZeroRotator, SpawnParameters);
    if (!Camera) return;

    if (PanelMode == 5) SetPanel(0);
    CancelLightInteraction();
    ShowToast(TEXT(""));
    OverviewPawn = Pawn;
    OverviewPreviousView = Controller->GetViewTarget();
    OverviewPreviousRotation = Controller->GetControlRotation();
    bOverviewPawnInputEnabled = Pawn->InputEnabled();
    Controller->SetIgnoreMoveInput(true);
    Controller->SetIgnoreLookInput(true);
    Pawn->DisableInput(Controller);
    Pawn->ConsumeMovementInputVector();
    if (auto* Character = Cast<ACharacter>(Pawn)) Character->GetCharacterMovement()->StopMovementImmediately();

    Camera->GetCameraComponent()->SetFieldOfView(65.f);
    OverviewCamera = Camera;
    bOverviewActive = true;
    OverviewRotation = FRotator(DefaultPitch, 65., 0.);
    OverviewDistance = DefaultDistance;
    UpdateOverviewCamera();
    Controller->SetViewTarget(Camera);
    Controller->PlayerCameraManager->UpdateCamera(0.f);
    if (Overlay) Overlay->RefreshPanel();
}

void ACourseworkHUD::LeaveOverview(bool bRestoreView)
{
    if (!IsOverviewActive()) return;
    ClearOverviewSection();
    bOverviewActive = false;

    auto* Camera = OverviewCamera.Get();
    auto* Pawn = OverviewPawn.Get();
    auto* PreviousView = OverviewPreviousView.Get();
    OverviewCamera.Reset();
    OverviewPawn.Reset();
    OverviewPreviousView.Reset();

    if (auto* Controller = GetOwningPlayerController())
    {
        Controller->SetIgnoreMoveInput(false);
        Controller->SetIgnoreLookInput(false);
        if (Pawn && Pawn == Controller->GetPawn())
        {
            if (bOverviewPawnInputEnabled) Pawn->EnableInput(Controller);
            if (bRestoreView) Controller->SetControlRotation(OverviewPreviousRotation);
        }
        if (bRestoreView && Camera && Controller->GetViewTarget() == Camera)
        {
            AActor* Target = PreviousView && Pawn == Controller->GetPawn() ? PreviousView : Controller->GetPawn();
            Controller->SetViewTarget(Target ? Target : Controller);
            if (Controller->PlayerCameraManager) Controller->PlayerCameraManager->UpdateCamera(0.f);
        }
    }
    if (Camera) Camera->Destroy();
    if (bRestoreView && Overlay) Overlay->RefreshPanel();
}

void ACourseworkHUD::TickOverview()
{
    if (!IsOverviewActive()) return;
    auto* Controller = GetOwningPlayerController();
    if (!Controller || !OverviewCamera.IsValid() || Controller->GetViewTarget() != OverviewCamera.Get()
        || Controller->GetPawn() != OverviewPawn.Get() || IsSafetyDrillRunning())
    {
        LeaveOverview();
        return;
    }

    if (!Controller->IsInputKeyDown(EKeys::RightMouseButton)) return;

    float DeltaX, DeltaY;
    Controller->GetInputMouseDelta(DeltaX, DeltaY);
    if (FMath::IsNearlyZero(DeltaX) && FMath::IsNearlyZero(DeltaY)) return;
    OverviewRotation.Yaw = FRotator::NormalizeAxis(OverviewRotation.Yaw + DeltaX * OrbitSensitivity);
    OverviewRotation.Pitch = FMath::Clamp(OverviewRotation.Pitch + DeltaY * OrbitSensitivity, TopPitch, -32.);
    UpdateOverviewCamera();
}

void ACourseworkHUD::ToggleOverviewTopView()
{
    if (!IsOverviewActive()) return;
    OverviewRotation.Pitch = FMath::IsNearlyEqual(OverviewRotation.Pitch, TopPitch) ? DefaultPitch : TopPitch;
    UpdateOverviewCamera();
}

void ACourseworkHUD::ZoomOverview(float Delta)
{
    if (FMath::IsNearlyZero(Delta)) return;
    OverviewDistance = FMath::Clamp(OverviewDistance * FMath::Pow(.88, Delta), MinDistance, MaxDistance);
    UpdateOverviewCamera();
}

void ACourseworkHUD::UpdateOverviewCamera()
{
    if (auto* Camera = OverviewCamera.Get())
    {
        Camera->SetActorLocationAndRotation(HouseCenter - OverviewRotation.Vector() * OverviewDistance, OverviewRotation);
    }
}

void ACourseworkHUD::TickOverviewAcceptance()
{
    if (!bLightingReady || !IsSafetyReady()) return;
    auto* Controller = GetOwningPlayerController();
    auto* Pawn = Controller->GetPawn();
    struct FWalkthroughPose { FVector Position; FRotator Rotation; };
    static FWalkthroughPose WalkthroughPose;
    const double Now = GetWorld()->GetRealTimeSeconds();
    auto Key = [Controller](const FKey& Input, bool bPressed)
    {
        Controller->InputKey(FInputKeyParams(Input, bPressed ? IE_Pressed : IE_Released, bPressed ? 1. : 0.));
    };
    auto Tap = [&Key](const FKey& Input) { Key(Input, true); Key(Input, false); };
    auto Axis = [Controller](const FKey& Input, double Delta)
    {
        Controller->InputKey(FInputKeyParams(Input, Delta, 1.f / 60.f, 1));
    };
    auto Check = [this](const TCHAR* Name, bool bPass)
    {
        TestResults.Add(FString::Printf(TEXT("{\"case\":\"%s\",\"passed\":%s}"), Name, bPass ? TEXT("true") : TEXT("false")));
        UE_LOG(LogTemp, Display, TEXT("OVERVIEW_CHECK %s"), *TestResults.Last());
    };

    if (TestCase < 0)
    {
        TestCase = 0;
        TestCaseStart = Now;
        Check(TEXT("startup_is_first_person"), !IsOverviewActive() && Controller->GetViewTarget() == Pawn);
        InitializeTimeOfDay();
        SetTimeFlowing(false);
        Tap(EKeys::V);
        return;
    }
    if (Now - TestCaseStart < .5) return;
    TestCaseStart = Now;

    switch (TestCase++)
    {
    case 0:
        Check(TEXT("v_switches_to_separate_camera"), IsOverviewActive() && OverviewCamera.IsValid()
            && Controller->GetViewTarget() == OverviewCamera.Get() && Controller->GetPawn() == OverviewPawn.Get());
        Check(TEXT("camera_stays_above_the_house"), Controller->PlayerCameraManager->GetCameraLocation().Z > 1600.);
        Check(TEXT("movement_and_look_blocked"), Controller->IsMoveInputIgnored() && Controller->IsLookInputIgnored() && !Pawn->InputEnabled());
        WalkthroughPose = {Pawn->GetActorLocation(), Controller->GetControlRotation()};
        FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/TEXT("Screenshots/Overview_orbit.png"), true, false);
        Key(EKeys::W, true);
        Key(EKeys::RightMouseButton, true);
        Tap(EKeys::E);
        break;
    case 1:
        Axis(EKeys::MouseX, 120.);
        Axis(EKeys::MouseWheelAxis, 1.);
        break;
    case 2:
        Key(EKeys::RightMouseButton, false);
        Key(EKeys::W, false);
        Check(TEXT("right_drag_rotates"), !FMath::IsNearlyEqual(OverviewRotation.Yaw, 65.));
        Check(TEXT("wheel_moves_camera_closer"), OverviewDistance < DefaultDistance);
        Check(TEXT("walk_and_interact_leave_pawn_in_place"), Pawn->GetActorLocation().Equals(WalkthroughPose.Position, 1.)
            && !bLightKeyHeld && !TargetActor.IsValid() && !TargetComponent.IsValid());
        Tap(EKeys::T);
        break;
    case 3:
        Check(TEXT("t_selects_top_view"), FMath::IsNearlyEqual(Controller->PlayerCameraManager->GetCameraRotation().Pitch, TopPitch, .01));
        FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/TEXT("Screenshots/Overview_top.png"), true, false);
        Tap(EKeys::T);
        break;
    case 4:
        Check(TEXT("t_returns_to_angle"), FMath::IsNearlyEqual(Controller->PlayerCameraManager->GetCameraRotation().Pitch, DefaultPitch, .01));
        Tap(EKeys::Escape);
        break;
    case 5:
        Check(TEXT("escape_restores_view_and_input"), !IsOverviewActive() && PanelMode == 0
            && Controller->GetViewTarget() == Pawn && !Controller->IsMoveInputIgnored() && !Controller->IsLookInputIgnored() && Pawn->InputEnabled());
        Check(TEXT("exit_restores_position_and_heading"), Pawn->GetActorLocation().Equals(WalkthroughPose.Position, 1.)
            && Controller->GetControlRotation().Equals(WalkthroughPose.Rotation, .01));
        ToggleMap();
        Check(TEXT("map_can_open_overview"), PanelMode == 5);
        ToggleOverview();
        Check(TEXT("map_handoff_clears_panel"), PanelMode == 0 && IsOverviewActive());
        ToggleControls();
        Check(TEXT("tab_leaves_overview_and_opens_controls"), PanelMode == 6 && !IsOverviewActive());
        SetPanel(0);
        ToggleOverview();
        TriggerKitchenAlarm();
        Check(TEXT("drill_returns_to_walking"), IsSafetyDrillRunning() && !IsOverviewActive() && Controller->GetViewTarget() == Pawn
            && !Controller->IsMoveInputIgnored() && Pawn->InputEnabled());
        Tap(EKeys::V);
        break;
    default:
        Check(TEXT("drill_blocks_overview"), IsSafetyDrillRunning() && !IsOverviewActive());
        ResetKitchenAlarm();
        ToggleOverview();
        Check(TEXT("overview_available_after_drill_reset"), !IsSafetyDrillRunning() && IsOverviewActive());
        ToggleOverview();
        Check(TEXT("v_returns_to_walking"), !IsOverviewActive() && Controller->GetViewTarget() == Pawn && Pawn->InputEnabled());
        FFileHelper::SaveStringToFile(TEXT("{\"checks\":[") + FString::Join(TestResults, TEXT(",")) + TEXT("]}"),
            *(FPaths::ProjectSavedDir()/TEXT("OverviewAcceptance.json")));
        TestMode.Empty();
        QuitApplication();
        break;
    }
}
