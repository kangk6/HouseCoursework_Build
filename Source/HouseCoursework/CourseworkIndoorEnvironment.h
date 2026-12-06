#pragma once

#include "CourseworkRooms.h"

namespace CourseworkIndoor
{
struct FReading
{
    double Temperature;
    double RelativeHumidity;
    double PM25;
};

inline double SaturationPressure(double Temperature)
{
    return 6.112 * FMath::Exp(17.67 * Temperature / (Temperature + 243.5));
}

inline FReading Outdoor(double Hour, double Cloud, double Rain)
{
    const double Warmth = .5 + .5 * FMath::Cos((Hour - 15.) * (PI / 12.));
    return {20. + (7. - 2. * Cloud) * Warmth - 3. * Rain,
        FMath::Clamp(69. - 19. * Warmth + 9. * Cloud + 19. * Rain, 35., 96.),
        12. + 12. * (1. - Rain)};
}

struct FRoomAir
{
    double Temperature = 24.;
    double VapourPressure = SaturationPressure(24.) * .55;
    double PM25 = 16.;

    FReading Read() const
    {
        return {Temperature, 100. * VapourPressure / SaturationPressure(Temperature), PM25};
    }

    void Advance(int32 Room, const FReading& Outside, double Sun, double Ventilation, double Seconds)
    {
        if (!FMath::IsFinite(Seconds) || Seconds <= 0.) return;
        // One well-mixed zone per room. Exchange is a teaching calibration of the
        // relative airflow solver. Moisture is mixed as vapour pressure, not RH.
        const double SolarGain[] = {1.6, 1.1, .9, 1.5, 2.2, .25, .2, 1.3, .4};
        const double Moisture[] = {.17, .25, .72, .22, .16, .95, .9, .22, .1};
        const double Particles[] = {5., 2., 19., 2., 2.5, 1., 1., 4., 1.};
        static_assert(UE_ARRAY_COUNT(SolarGain) == CourseworkRooms::Count);
        const double Hours = Seconds / 3600.;
        const double Exchange = .30 + 5.2 * FMath::Clamp(Ventilation, 0., 1.);
        auto Towards = [Hours](double Value, double Target, double Rate)
        {
            return FMath::Lerp(Target, Value, FMath::Exp(-Rate * Hours));
        };

        const double HeatRate = .65 + Exchange * .42;
        const double IndoorHeat = 24. + Sun * SolarGain[Room] + (Room == 2 ? .9 : 0.);
        Temperature = Towards(Temperature, (.65 * IndoorHeat + Exchange * .42 * Outside.Temperature) / HeatRate, HeatRate);
        const double OutdoorVapour = SaturationPressure(Outside.Temperature) * Outside.RelativeHumidity / 100.;
        VapourPressure = Towards(VapourPressure, OutdoorVapour + Moisture[Room] / Exchange, Exchange);
        VapourPressure = FMath::Min(VapourPressure, SaturationPressure(Temperature));

        constexpr double Deposition = .55;
        const double Penetration = FMath::Lerp(.55, 1., FMath::Clamp(Ventilation * 2., 0., 1.));
        PM25 = Towards(PM25, (Exchange * Penetration * Outside.PM25 + Particles[Room]) / (Exchange + Deposition),
            Exchange + Deposition);
    }
};
}
