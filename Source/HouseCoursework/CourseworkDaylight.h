#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "UObject/StrongObjectPtr.h"
#include "RenderCommandFence.h"
#include "CourseworkDaylight.generated.h"

// Renders the shared 24-hour clock; household lighting is untouched.
UCLASS()
class HOUSECOURSEWORK_API ACourseworkDaylight : public AActor
{
    GENERATED_BODY()
public:
    ACourseworkDaylight();
    bool Apply(float Hour);
    bool Snap(float Hour);
    void Restore();
    bool IsActive()const{return bActive;}
    float GetHour()const{return Hour;}
    float GetElevation()const{return Elevation;}
    float GetRenderedElevation()const;
    bool CheckRestored()const;
    float GetSunIntensity()const;
    float GetSkyIntensity()const;
    float GetRenderedHour()const{return RenderedHour;}
    bool UsesRealtimeSky()const;
    FRotator GetSunRotation()const;
    void SetWeather(float Cover,float Direct,float Diffuse,float Light);
    bool IsSunShadowed()const;
    bool HasCelestialSky()const;
    FVector GetMoonDirection()const;
    float GetCelestialSunAmount()const{return CelestialSunAmount;}
    float GetCelestialMoonAmount()const{return CelestialMoonAmount;}
    float GetCelestialStarAmount()const{return CelestialStarAmount;}
    float GetMoonIntensity()const;
    bool CheckCelestialParameters()const;
    float GetPreviewWeight()const{return PreviewWeight;}
    bool IsAtmosphereVisible()const;
    bool IsSkyLowerHemisphereBlack()const;
    FLinearColor GetSkyLowerHemisphereColor()const;
    FLinearColor GetSkyLightColor()const;
    float GetWeatherCover()const{return WeatherCover;}
    float GetWeatherDirect()const{return WeatherDirect;}
    float GetWeatherDiffuse()const{return WeatherDiffuse;}
    // Strictly opt-in diagnostic probes; unused during normal gameplay.
    void SetDiagSkyIntensity(float Value);
    void ClearDiagSkyIntensity();
    void SetDiagSkyColor(FLinearColor Color);
    void ClearDiagSkyColor();
    void SetDiagSkyLowerHemisphere(bool bBlack,FLinearColor Color);
    void ClearDiagSkyLowerHemisphere();
    virtual void Tick(float DeltaSeconds)override;
    virtual void EndPlay(const EEndPlayReason::Type Reason)override;
private:
    struct FActorState {TWeakObjectPtr<AActor> Actor;bool Hidden;bool Tick;};
    struct FComponentState {TWeakObjectPtr<USceneComponent> Component;bool Visible;float AmbientIntensity=-1,FogDensity=-1,SecondFogDensity=-1;bool AtmosphereSun=false;float FogMaxOpacity=-1;};
    struct FSkyParameters {TWeakObjectPtr<class UMaterialInstanceDynamic> Material;TArray<TPair<FName,FLinearColor>> Colors;TArray<TPair<FName,float>> Brightness;};
    TArray<FSkyParameters> SkyParameters;
    struct FWeatherSky{TWeakObjectPtr<class UStaticMeshComponent> Mesh;int32 Slot=0;TWeakObjectPtr<class UMaterialInterface> Original;TWeakObjectPtr<class UMaterialInstanceDynamic> Material;TArray<TPair<FName,FLinearColor>> Colors;TArray<TPair<FName,float>> Brightness;FLinearColor Direction;};
    TArray<FWeatherSky> WeatherSkies;
    float WeatherCover=.1f,WeatherDirect=1,WeatherDiffuse=1,WeatherLight=1;
    struct FMeshState {TWeakObjectPtr<class UStaticMeshComponent> Component;TWeakObjectPtr<class UStaticMesh> Original;};
    TArray<FMeshState> Meshes;
    TArray<TStrongObjectPtr<UObject>> OriginalMeshReferences;
    UPROPERTY() TArray<TObjectPtr<class UStaticMesh>> ComparisonMeshes;
    TArray<FActorState> Actors;
    TArray<FComponentState> Components;
    UPROPERTY() TObjectPtr<class UStaticMeshComponent> BackgroundGround;
    UPROPERTY() TObjectPtr<class UDirectionalLightComponent> Sun;
    UPROPERTY() TObjectPtr<class UDirectionalLightComponent> Moon;
    UPROPERTY() TObjectPtr<class UMaterialInterface> CelestialMaterial;
    float CelestialSunAmount=0,CelestialMoonAmount=0,CelestialStarAmount=0;
    void UpdateCelestial(float SolarElevation,float Cloud);
    UPROPERTY() TObjectPtr<class USkyAtmosphereComponent> Atmosphere;
    UPROPERTY() TObjectPtr<class USkyLightComponent> Sky;
    UPROPERTY() TObjectPtr<class APostProcessVolume> Exposure;
    UPROPERTY() TObjectPtr<class APostProcessVolume> LensEffects;
    bool bActive=false;
    float Hour=12,Elevation=0;
    float RenderedHour=12,PreviewWeight=0;
    int32 OriginalSkyTimeSlice=1;
    bool bChangedSkyTimeSlice=false;
    FRenderCommandFence AtmosphereReadyFence;
    uint64 AtmosphereFenceFrame=0;
    bool bAtmosphereFenceStarted=false;
    bool bDiagSkyIntensityOverride=false;
    float DiagSkyIntensity=0.08f;
    bool bDiagSkyColorOverride=false;
    FLinearColor DiagSkyColor=FLinearColor::White;
    bool bDiagSkyLowerOverride=false;
    bool bDiagSkyLowerBlack=true;
    FLinearColor DiagSkyLowerColor=FLinearColor::Black;
    void UpdateLighting();
};
