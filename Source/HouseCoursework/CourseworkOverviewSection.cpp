#include "CourseworkHUD.h"
#include "CourseworkOverlay.h"
#include "CourseworkVentilation.h"
#include "Algo/MinElement.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
    bool IsInMainHouse(const FVector& Position)
    {
        return Position.X >= -2580. && Position.X <= -1520.
            && Position.Y >= 8890. && Position.Y <= 10820.;
    }

    constexpr double UpperFloorHeight = 314.;
    constexpr double UpperCeilingHeight = 560.;
    constexpr double StoreySpacing = 260.;
}

void ACourseworkHUD::ShowOverviewExterior() { SetOverviewSection(0); }
void ACourseworkHUD::ShowOverviewUpperFloor() { SetOverviewSection(1); }
void ACourseworkHUD::ShowOverviewGroundFloor() { SetOverviewSection(2); }

void ACourseworkHUD::SetOverviewSection(int32 Section)
{
    if (!IsOverviewActive() || OverviewSection == Section) return;
    auto* Controller = GetOwningPlayerController();
    if (!Controller) return;
    ClearOverviewSection();
    OverviewSection = Section;
    if (Section == 0)
    {
        if (Overlay) Overlay->RefreshPanel();
        return;
    }

    const bool bGroundFloor = Section == 2;
    UStaticMesh* FloorPlane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    TArray<UStaticMeshComponent*> Slabs;
    FBox StairOpening(ForceInit);
    for (TActorIterator<AActor> Actor(GetWorld()); Actor; ++Actor)
    {
        TInlineComponentArray<UPrimitiveComponent*> Parts(*Actor);
        for (auto* Part : Parts)
        {
            const auto* MeshPart = Cast<UStaticMeshComponent>(Part);
            if (!MeshPart && !Part->IsA<USkeletalMeshComponent>()) continue;
            const UStaticMesh* Mesh = MeshPart ? MeshPart->GetStaticMesh() : nullptr;
            if (MeshPart && !Mesh) continue;
            const FBox Bounds = Part->Bounds.GetBox();
            const bool bSolar = *Actor == SolarInstallation.Get();
            const FString MeshName = Mesh ? Mesh->GetName() : FString();
            const bool bMainPorchRoof = Actor->GetFName() == FName(TEXT("BP_Terrace_Roof_C2_0"))
                && MeshName.StartsWith(TEXT("SM_Porch_Roof"));
            if (!bSolar && !bMainPorchRoof && !IsInMainHouse(Bounds.GetCenter())) continue;

            const bool bRoof = MeshName.StartsWith(TEXT("SM_Roof_C")) || bMainPorchRoof;
            const bool bSlab = MeshName.StartsWith(TEXT("SM_Floor_1-2-Attic"));
            // The authored stairs combine treads, upper landing and guardrails
            // in one mesh. Exclude that assembly from the ground-floor display.
            const bool bConnectingStairs = bGroundFloor && MeshName == TEXT("SM_Stairs_D_1-2-Attic");
            if (bGroundFloor && MeshName == TEXT("SM_Stairs_D_Floor")) StairOpening = Bounds;
            const double Cut = bGroundFloor ? UpperFloorHeight : UpperCeilingHeight;
            const bool bAboveFloor = !bSlab && Bounds.Min.Z >= Cut;
            if ((!bSolar && !bRoof && !bAboveFloor && !bConnectingStairs && !(bSlab && FloorPlane))
                || Controller->HiddenPrimitiveComponents.Contains(Part)) continue;
            if (bSlab && Part->IsVisible() && !Part->bHiddenInGame) Slabs.Add(CastChecked<UStaticMeshComponent>(Part));

            // This list is applied to the player's render view. The source mesh
            // remains registered for collision, lighting and simulation.
            Controller->HiddenPrimitiveComponents.Add(Part);
            OverviewHiddenParts.Add(Part);
        }
    }

    if (!Slabs.IsEmpty())
    {
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.ObjectFlags |= RF_Transient;
        auto* FloorActor = GetWorld()->SpawnActor<AActor>(SpawnParameters);
        if (FloorActor)
        {
            OverviewSectionFloor = FloorActor;
            auto* Root = NewObject<USceneComponent>(FloorActor);
            FloorActor->SetRootComponent(Root);
            FloorActor->AddInstanceComponent(Root);
            Root->RegisterComponent();
            const FVector PlaneSize = FloorPlane->GetBounds().GetBox().GetSize();
            auto AddFloorSurface = [&](const FBox& Bounds, const UStaticMeshComponent& Finish, double Height)
            {
                const FVector Size = Bounds.GetSize();
                auto* Surface = NewObject<UStaticMeshComponent>(FloorActor);
                FloorActor->AddInstanceComponent(Surface);
                Surface->SetupAttachment(Root);
                Surface->SetStaticMesh(FloorPlane);
                Surface->SetMaterial(0, Finish.GetMaterial(0));
                Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Surface->SetCanEverAffectNavigation(false);
                Surface->SetCastShadow(false);
                Surface->SetAffectDistanceFieldLighting(false);
                Surface->SetRelativeLocation(FVector(Bounds.GetCenter().X, Bounds.GetCenter().Y, Height));
                Surface->SetRelativeScale3D(FVector(Size.X / PlaneSize.X, Size.Y / PlaneSize.Y, 1.));
                Surface->RegisterComponent();
            };
            for (auto* Slab : Slabs)
            {
                // Each slab combines three levels. Draw its surface for the
                // selected storey without bringing its ceiling into view.
                const FBox Bounds = Slab->Bounds.GetBox();
                const double BaseHeight = Bounds.Min.Z + (bGroundFloor ? 0. : StoreySpacing);
                AddFloorSurface(Bounds, *Slab, BaseHeight + .1);
            }
            if (StairOpening.IsValid)
            {
                const auto* NearestSlab = *Algo::MinElementBy(Slabs, [&StairOpening](const auto* Slab)
                {
                    return FVector::DistSquared2D(Slab->Bounds.Origin, StairOpening.GetCenter());
                });
                // The combined stair mesh also provides the ground surface
                // inside this footprint. Cover it only in the floor display.
                AddFloorSurface(StairOpening, *NearestSlab, NearestSlab->Bounds.GetBox().Min.Z + .05);
            }
        }
    }
    if (Overlay) Overlay->RefreshPanel();
}

void ACourseworkHUD::ClearOverviewSection()
{
    if (auto* Controller = GetOwningPlayerController())
    {
        for (const auto& Part : OverviewHiddenParts) Controller->HiddenPrimitiveComponents.RemoveSingleSwap(Part);
    }
    OverviewHiddenParts.Reset();
    if (auto* Floor = OverviewSectionFloor.Get()) Floor->Destroy();
    OverviewSectionFloor.Reset();
    OverviewSection = 0;
}

void ACourseworkHUD::TickOverviewSectionAcceptance()
{
    if (!bLightingReady || !IsSafetyReady()) return;
    auto* Controller = GetOwningPlayerController();
    const double Now = GetWorld()->GetRealTimeSeconds();
    auto Tap = [Controller](const FKey& Key)
    {
        Controller->InputKey(FInputKeyParams(Key, IE_Pressed, 1.));
        Controller->InputKey(FInputKeyParams(Key, IE_Released, 0.));
    };
    auto Check = [this](const TCHAR* Name, bool bPass)
    {
        TestResults.Add(FString::Printf(TEXT("{\"case\":\"%s\",\"passed\":%s}"), Name, bPass ? TEXT("true") : TEXT("false")));
        UE_LOG(LogTemp, Display, TEXT("SECTION_CHECK %s"), *TestResults.Last());
    };
    auto Screenshot = [](const TCHAR* Name)
    {
        FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("Screenshots") / Name, true, false);
    };
    auto TraceHouseRoof = [this]()
    {
        FHitResult Hit;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(OverviewRoof), true);
        GetWorld()->LineTraceSingleByChannel(Hit, FVector(-2225, 9520, 1350), FVector(-2225, 9520, 600),
            ECC_Visibility, Query);
        return Hit;
    };
    auto HiddenInPlayerView = [Controller](UPrimitiveComponent* Part)
    {
        if (!Part) return false;
        TSet<FPrimitiveComponentId> Hidden;
        Controller->BuildHiddenComponentList(Controller->GetFocalLocation(), Hidden);
        return Hidden.Contains(Part->ComponentId);
    };

    struct FWalkthroughState
    {
        TWeakObjectPtr<UPrimitiveComponent> Roof;
        TWeakObjectPtr<UStaticMeshComponent> Stairs;
        TWeakObjectPtr<UPrimitiveComponent> ExistingHidden;
        ECollisionEnabled::Type RoofCollision = ECollisionEnabled::NoCollision;
        FVector Position;
        int32 UpperHidden = 0;
    };
    static FWalkthroughState Walkthrough;
    if (TestCase < 0)
    {
        TestCase = 0;
        TestCaseStart = Now;
        InitializeTimeOfDay();
        SetTimeFlowing(false);
        Walkthrough = FWalkthroughState();
        auto* Roof = TraceHouseRoof().GetComponent();
        Walkthrough.Roof = Roof;
        if (Roof) Walkthrough.RoofCollision = Roof->GetCollisionEnabled();
        Walkthrough.Position = Controller->GetPawn()->GetActorLocation();
        for (TActorIterator<AActor> Actor(GetWorld()); Actor; ++Actor)
        {
            TInlineComponentArray<UStaticMeshComponent*> Parts(*Actor);
            for (auto* Part : Parts)
            {
                const UStaticMesh* Mesh = Part->GetStaticMesh();
                if (!Mesh || !IsInMainHouse(Part->Bounds.Origin)) continue;
                if (Mesh->GetName() == TEXT("SM_Stairs_D_1-2-Attic")) Walkthrough.Stairs = Part;
                if (!Walkthrough.ExistingHidden.IsValid() && Mesh->GetName().StartsWith(TEXT("SM_Roof_C")) && Part != Roof)
                {
                    Walkthrough.ExistingHidden = Part;
                }
            }
            if (Walkthrough.ExistingHidden.IsValid() && Walkthrough.Stairs.IsValid()) break;
        }
        if (Walkthrough.ExistingHidden.IsValid()) Controller->HiddenPrimitiveComponents.AddUnique(Walkthrough.ExistingHidden);
        Check(TEXT("authored_roof_blocks_visibility"), Roof && Walkthrough.RoofCollision != ECollisionEnabled::NoCollision);
        Tap(EKeys::V);
        return;
    }
    if (Now - TestCaseStart < .8) return;
    TestCaseStart = Now;
    auto* Roof = Walkthrough.Roof.Get();

    switch (TestCase++)
    {
    case 0:
        Check(TEXT("overview_opens_as_full_house"), IsOverviewActive() && OverviewSection == 0 && OverviewHiddenParts.IsEmpty());
        Tap(EKeys::Two);
        break;
    case 1:
        Walkthrough.UpperHidden = OverviewHiddenParts.Num();
        Check(TEXT("upper_section_hides_roof_only_in_player_view"), OverviewSection == 1
            && Walkthrough.UpperHidden >= 30 && HiddenInPlayerView(Roof) && Roof->IsVisible()
            && OverviewSectionFloor.IsValid());
        Check(TEXT("section_keeps_authored_roof_collision"), TraceHouseRoof().GetComponent() == Roof
            && Roof && Roof->GetCollisionEnabled() == Walkthrough.RoofCollision);
        Check(TEXT("upper_section_keeps_connecting_stairs"), Walkthrough.Stairs.IsValid() && !HiddenInPlayerView(Walkthrough.Stairs.Get()));
        Screenshot(TEXT("Section_upper.png"));
        break;
    case 2:
        Tap(EKeys::Three);
        break;
    case 3:
    {
        TInlineComponentArray<UStaticMeshComponent*> Surfaces;
        if (auto* Floor = OverviewSectionFloor.Get()) Floor->GetComponents(Surfaces);
        Check(TEXT("ground_section_reveals_lower_storey"), OverviewSection == 2
            && OverviewHiddenParts.Num() > Walkthrough.UpperHidden + 100 && Surfaces.Num() >= 28);
        Check(TEXT("display_floor_has_no_collision_or_shadow"), !Surfaces.IsEmpty() && !Surfaces.ContainsByPredicate([](const auto* Surface)
        {
            return Surface->GetCollisionEnabled() != ECollisionEnabled::NoCollision || Surface->CastShadow;
        }));
        Check(TEXT("visible_cut_keeps_same_roof_trace"), TraceHouseRoof().GetComponent() == Roof);
        Check(TEXT("ground_section_excludes_combined_stairs_from_view"), Walkthrough.Stairs.IsValid()
            && HiddenInPlayerView(Walkthrough.Stairs.Get()) && Walkthrough.Stairs->IsVisible()
            && Walkthrough.Stairs->GetCollisionEnabled() != ECollisionEnabled::NoCollision);
        Check(TEXT("ground_display_covers_footprint_under_hidden_stairs"), Surfaces.ContainsByPredicate([](const auto* Surface)
        {
            const FVector Center = Surface->Bounds.Origin;
            return FMath::IsNearlyEqual(Center.X, -2190., 1.) && FMath::IsNearlyEqual(Center.Y, 10300., 1.)
                && FMath::IsNearlyEqual(Center.Z, 60., 1.);
        }));
        Screenshot(TEXT("Section_ground.png"));
        break;
    }
    case 4:
        Tap(EKeys::T);
        for(int32 Index=0;Ventilation&&Index<Ventilation->GetWindowCount();++Index)
            if(Ventilation->GetWindowRoom(Index)==0&&Ventilation->GetWindowInward(Index).X>.5f)
            {
                Ventilation->ToggleWindow(Index);
                break;
            }
        Tap(EKeys::F);
        break;
    case 5:
        ZoomOverview(2.f);
        Screenshot(TEXT("Section_airfield_single_side.png"));
        break;
    case 6:
        SetRoomWindows(0, true);
        SetRoomWindows(2, true);
        break;
    case 7:
        break;
    case 8:
        Check(TEXT("top_view_shows_ground_floor_airflow"), Ventilation && IsAirflowDisplayed()
            && Ventilation->GetCrossPathCount() > 0 && Ventilation->CheckAirflowDrawing());
        Check(TEXT("visible_velocity_field_covers_floor_without_crossing_solids"),
            Ventilation && Ventilation->CheckFieldCoverage(0) && Ventilation->CheckFieldTraces());
        Check(TEXT("living_room_lower_apertures_have_clear_inlet_and_outlet_transitions"),
            Ventilation && Ventilation->CheckLowerWindowTransitions(0));
        Screenshot(TEXT("Section_ground_top.png"));
        break;
    case 9:
        Tap(EKeys::Two);
        break;
    case 10:
        Check(TEXT("upper_view_excludes_ground_floor_airflow"), IsAirflowDisplayed() && Ventilation && !Ventilation->CheckAirflowDrawing());
        Tap(EKeys::Three);
        Tap(EKeys::F);
        break;
    case 11:
        Check(TEXT("airflow_has_keyboard_toggle"), !IsAirflowDisplayed());
        CloseAllWindows();
        Tap(EKeys::One);
        break;
    case 12:
        Check(TEXT("one_restores_full_geometry"), OverviewSection == 0 && !OverviewSectionFloor.IsValid()
            && OverviewHiddenParts.IsEmpty() && !HiddenInPlayerView(Roof));
        Tap(EKeys::Three);
        break;
    case 13:
        Tap(EKeys::Escape);
        break;
    case 14:
        Check(TEXT("leave_section_restores_walkthrough"), !IsOverviewActive() && OverviewSection == 0 && !OverviewSectionFloor.IsValid()
            && OverviewHiddenParts.IsEmpty() && !HiddenInPlayerView(Roof) && Controller->GetViewTarget() == Controller->GetPawn()
            && Controller->GetPawn()->GetActorLocation().Equals(Walkthrough.Position, 1.));
        Check(TEXT("external_view_exclusion_is_preserved"), Walkthrough.ExistingHidden.IsValid()
            && HiddenInPlayerView(Walkthrough.ExistingHidden.Get()));
        Check(TEXT("walkthrough_restores_stair_rendering"), Walkthrough.Stairs.IsValid()
            && !HiddenInPlayerView(Walkthrough.Stairs.Get()));
        ToggleOverview();
        ShowOverviewUpperFloor();
        TriggerKitchenAlarm();
        Check(TEXT("drill_clears_cut_before_resuming_walkthrough"), IsSafetyDrillRunning() && !IsOverviewActive()
            && OverviewHiddenParts.IsEmpty() && !HiddenInPlayerView(Roof));
        Tap(EKeys::V);
        break;
    default:
        Check(TEXT("section_unavailable_during_drill"), IsSafetyDrillRunning() && !IsOverviewActive() && OverviewSection == 0);
        ResetKitchenAlarm();
        Controller->HiddenPrimitiveComponents.RemoveSingleSwap(Walkthrough.ExistingHidden);
        FFileHelper::SaveStringToFile(TEXT("{\"checks\":[") + FString::Join(TestResults, TEXT(",")) + TEXT("]}"),
            *(FPaths::ProjectSavedDir() / TEXT("OverviewSectionAcceptance.json")));
        TestMode.Empty();
        QuitApplication();
        break;
    }
}
