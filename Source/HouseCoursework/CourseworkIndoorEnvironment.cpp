#include "CourseworkIndoorEnvironment.h"
#include "CourseworkHUD.h"

void ACourseworkHUD::TickIndoorEnvironment(float DeltaSeconds)
{
    if (IsEnergySuspended() || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.f)
    {
        IndoorElapsed = 0.;
        return;
    }
    IndoorElapsed += DeltaSeconds;
    if (IndoorElapsed < .25) return;

    const double SimSeconds = IndoorElapsed * 1440. / Clock.DayMinutes;
    IndoorElapsed = 0.;
    OutdoorEnvironment = CourseworkIndoor::Outdoor(GetDaylightHour(), Weather.Amount(), Weather.Rain);
    const double Sun = FMath::Clamp(GetDaylightElevation() / 50., 0., 1.) * Weather.Daylight();
    for (int32 Room = 0; Room < CourseworkRooms::Count; ++Room)
        IndoorRooms[Room].Advance(Room, OutdoorEnvironment, Sun, GetRoomVentilation(Room), SimSeconds);
}
