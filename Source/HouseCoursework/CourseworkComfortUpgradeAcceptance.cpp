#include "CourseworkHUD.h"
#include "CourseworkDaylight.h"
#include "CourseworkOverlay.h"
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "TimerManager.h"
#include "UnrealClient.h"

namespace
{
void RequestShot(UWorld& World, const TCHAR* Name)
{
    const FString Path = FPaths::ProjectSavedDir() / TEXT("Screenshots") / Name;
    FTimerHandle Handle;
    World.GetTimerManager().SetTimer(Handle, [Path]() { FScreenshotRequest::RequestScreenshot(Path, true, false); }, .3f, false);
}
}

void ACourseworkHUD::TickStorageAcceptance()
{
    if (!bLightingReady) return;
    struct FRun { int32 Stage=0; double At=0, InitialCharge=0, LaterCharge=0; };
    static FRun Run;
    const double Now = GetWorld()->GetRealTimeSeconds();
    auto Record = [&](const TCHAR* Label, bool Pass)
    {
        TestResults.Add(FString::Printf(TEXT("{\"case\":\"%s\",\"passed\":%s}"), Label, Pass ? TEXT("true") : TEXT("false")));
    };
    auto Click = [&](double X, double Y) { return Overlay->ExerciseControlPointer({X,Y}); };
    auto Close = [](double A, double B) { return FMath::IsNearlyEqual(A, B, 1.e-7); };
    if (TestCase < 0)
    {
        TestCase = 0;
        Run = FRun();
        Run.At = Now;
        FCourseworkBattery Sample;
        Sample.bEnabled = true;
        auto Charge = FCourseworkSolarFlow::Balance(2000, 200);
        Sample.Dispatch(Charge, 3600);
        Record(TEXT("charge_limited_and_efficiency_applied"),
            Close(Sample.StoredKWh, 1.425) && Close(Charge.ChargeWatts, 1500) && Close(Charge.Export, 300));
        auto Discharge = FCourseworkSolarFlow::Balance(0, 2000);
        Sample.Dispatch(Discharge, 3600);
        Record(TEXT("empty_limit_keeps_energy_nonnegative"),
            Close(Sample.StoredKWh, 0) && Close(Discharge.DischargeWatts, 1.425 * .95 * 1000)
            && Close(Discharge.Import, Discharge.Load - Discharge.DischargeWatts));
        Sample.StoredKWh = 4.9;
        auto Full = FCourseworkSolarFlow::Balance(2000, 0);
        Sample.Dispatch(Full, 3600);
        Record(TEXT("full_limit_exports_remainder"), Close(Sample.StoredKWh, 5)
            && Close(Full.ChargeWatts, 100. / .95) && Close(Full.Generation, Full.Export + Full.ChargeWatts));
        auto NoGridCharge = FCourseworkSolarFlow::Balance(0, 500);
        Sample.Dispatch(NoGridCharge, 0);
        Record(TEXT("zero_elapsed_cannot_dispatch"), Close(Sample.StoredKWh, 5) && NoGridCharge.Import == 500);
        Record(TEXT("storage_is_opt_in"), !Battery.bEnabled && Battery.StoredKWh == 0);
        SetTimeFlowing(false);
        SetDaylightHour(12);
        Daylight->Snap(12);
        SetAllRoomLighting(true);
        SetPanel(8);
        return;
    }
    if (Now - Run.At < 1.) return;
    Run.At = Now;
    switch (Run.Stage++)
    {
    case 0:
        Record(TEXT("native_storage_tab_and_enable"), Click(1157,144) && GetEnergyPage()==2 && Click(1398,234) && Battery.bEnabled);
        Run.InitialCharge = Battery.StoredKWh;
        return;
    case 1:
        Record(TEXT("surplus_charges_battery_first"), SolarFlow.ChargeWatts>0 && SolarFlow.Import==0 && Battery.StoredKWh>Run.InitialCharge
            && Close(SolarFlow.Generation, SolarFlow.SelfUse+SolarFlow.Export+SolarFlow.ChargeWatts));
        Run.LaterCharge = Battery.StoredKWh;
        RequestShot(*GetWorld(), TEXT("Storage_charging.png"));
        return;
    case 2:
        SetDaylightHour(0);
        Daylight->Snap(0);
        Record(TEXT("seek_does_not_backfill_energy"), Battery.StoredKWh >= Run.LaterCharge);
        Run.LaterCharge = Battery.StoredKWh;
        return;
    case 3:
        Record(TEXT("night_discharge_serves_real_load"), SolarFlow.Generation==0 && SolarFlow.ChargeWatts==0
            && SolarFlow.DischargeWatts>0 && Battery.StoredKWh<Run.LaterCharge
            && Close(SolarFlow.Load,SolarFlow.Import+SolarFlow.DischargeWatts));
        Record(TEXT("cumulative_energy_conserved"), Close(SolarMeter.Generation,SolarMeter.SelfUse+SolarMeter.ChargeKWh+SolarMeter.Export)
            && Close(SolarMeter.Load,SolarMeter.SelfUse+SolarMeter.DischargeKWh+SolarMeter.Import));
        RequestShot(*GetWorld(), TEXT("Storage_discharging.png"));
        return;
    case 4:
        Run.LaterCharge=Battery.StoredKWh;
        Record(TEXT("reset_meter_retains_soc"), ResetEnergyMeter() && Battery.StoredKWh==Run.LaterCharge
            && SolarMeter.ChargeKWh==0 && SolarMeter.DischargeKWh==0);
        TriggerKitchenAlarm();
        return;
    case 5:
        Record(TEXT("fire_immobilizes_storage_and_meter"), IsSafetyDrillRunning() && Battery.StoredKWh==Run.LaterCharge
            && SolarFlow.ChargeWatts==0 && SolarFlow.DischargeWatts==0 && SolarMeter.Seconds==0);
        ResetKitchenAlarm();
        SetPanel(8);
        Record(TEXT("native_disable"), Click(1398,234) && !Battery.bEnabled);
        return;
    case 6:
        Record(TEXT("disabled_storage_restores_grid_path"), Battery.StoredKWh==Run.LaterCharge && SolarFlow.DischargeWatts==0
            && Close(SolarFlow.Import,SolarFlow.Load));
        return;
    default:
        FFileHelper::SaveStringToFile(TEXT("{\"checks\":[")+FString::Join(TestResults,TEXT(","))+TEXT("]}"),
            *(FPaths::ProjectSavedDir()/TEXT("StorageAcceptance.json")));
        TestMode.Empty();
        QuitApplication();
    }
}

void ACourseworkHUD::TickIndoorAcceptance()
{
    if (!bLightingReady) return;
    struct FRun { int32 Stage=0; double At=0; CourseworkIndoor::FReading Before{}; };
    static FRun Run;
    const double Now = GetWorld()->GetRealTimeSeconds();
    auto Record = [&](const TCHAR* Label, bool Pass)
    {
        TestResults.Add(FString::Printf(TEXT("{\"case\":\"%s\",\"passed\":%s}"), Label, Pass ? TEXT("true") : TEXT("false")));
    };
    auto Click = [&](double X, double Y) { return Overlay->ExerciseControlPointer({X,Y}); };
    if (TestCase < 0)
    {
        TestCase = 0;
        Run = FRun();
        Run.At = Now;
        const auto Clear = CourseworkIndoor::Outdoor(14,0,0), Rain = CourseworkIndoor::Outdoor(14,1,1);
        Record(TEXT("weather_coherently_changes_outdoor_boundary"), Rain.RelativeHumidity>Clear.RelativeHumidity
            && Rain.Temperature<Clear.Temperature && Rain.PM25<Clear.PM25);
        CourseworkIndoor::FRoomAir Closed, Open;
        Closed.PM25 = Open.PM25 = 70;
        Closed.Advance(2,Rain,.2,0,1800.);
        Open.Advance(2,Rain,.2,.85,1800.);
        Record(TEXT("ventilating_kitchen_dilutes_particles_with_clean_outdoor_air"), Open.PM25<Closed.PM25);
        Closed.PM25 = Open.PM25 = 4;
        Closed.Advance(0,Clear,.8,0,1800.);
        Open.Advance(0,Clear,.8,.85,1800.);
        Record(TEXT("open_window_can_admit_particles_when_outdoor_is_higher"), Open.PM25>Closed.PM25);
        SetTimeFlowing(false);
        SetTimeDayMinutes(6);
        SetDaylightHour(14);
        ChooseWeather(0);
        SetPanel(9);
        return;
    }
    const double Delay = Run.Stage==3 ? 10. : Run.Stage==1 ? 3. : 1.;
    if (Now - Run.At < Delay) return;
    Run.At = Now;
    switch (Run.Stage++)
    {
    case 0:
        Record(TEXT("native_indoor_page_and_kitchen_window_actions"),
            Click(150,373)&&GetComfortPage()==3&&Click(451,450)&&Click(1140,638)&&GetRoomOpenWindowCount(2)>0);
        Record(TEXT("floorplan_recess_does_not_select_kitchen"),
            !Click(395,655));
        Record(TEXT("floorplan_bathroom_wall_and_dining_corner_are_distinct"),
            Click(820,413) && Click(934,562) && Click(451,450));
        return;
    case 1:
        Record(TEXT("physical_opening_reaches_air_model"),
            GetRoomVentilation(2)>.04 && Click(925,247) && Click(476,247));
        RequestShot(*GetWorld(),TEXT("Indoor_upper_pm25.png"));
        return;
    case 2:
        Run.Before=GetOutdoorEnvironment();
        ChooseWeather(3);
        return;
    case 3:
        Record(TEXT("rain_reaches_live_estimates"), GetOutdoorEnvironment().PM25<Run.Before.PM25
            && GetOutdoorEnvironment().RelativeHumidity>Run.Before.RelativeHumidity);
        Record(TEXT("native_first_floor_and_close"),Click(370,247)&&Click(1355,638)&&GetRoomOpenWindowCount(2)==0);
        {
            bool Valid = true;
            for(int32 I=0;I<CourseworkRooms::Count;++I)
            {
                const auto R=GetIndoorEnvironment(I);
                Valid &= FMath::IsFinite(R.Temperature) && R.RelativeHumidity>0 && R.RelativeHumidity<=100.001 && R.PM25>=0;
            }
            Record(TEXT("all_room_values_finite_and_bounded"), Valid);
        }
        RequestShot(*GetWorld(),TEXT("Indoor_ground_rain.png"));
        Run.Before=GetIndoorEnvironment(2);
        TriggerKitchenAlarm();
        return;
    case 4:
        Record(TEXT("fire_freezes_estimates_and_disables_window_buttons"),
            IsSafetyDrillRunning() && GetIndoorEnvironment(2).PM25==Run.Before.PM25 && !Click(1140,638));
        ResetKitchenAlarm();
        SetPanel(9);
        RequestShot(*GetWorld(),TEXT("Indoor_restored.png"));
        return;
    default:
        FFileHelper::SaveStringToFile(TEXT("{\"checks\":[")+FString::Join(TestResults,TEXT(","))+TEXT("]}"),
            *(FPaths::ProjectSavedDir()/TEXT("IndoorAcceptance.json")));
        TestMode.Empty();
        QuitApplication();
    }
}
