#include "CourseworkVentilation.h"
#include "Algo/Reverse.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"

namespace
{
constexpr int32 NX=26, NY=53, Cells=NX*NY;
constexpr double Step=32., MinX=-2450., MinY=9050.;
constexpr float TraceStep=.12f;
const FVector2D Axes[]={{1,0},{-1,0},{0,1},{0,-1}};

FVector CellCenter(int32 Index,int32 Floor)
{
    return {MinX+Step*(Index%NX),MinY+Step*(Index/NX),Floor==0?226.:469.};
}

int32 CellAt(int32 X,int32 Y)
{
    return X>=0&&X<NX&&Y>=0&&Y<NY?Y*NX+X:INDEX_NONE;
}

double Dot(const TArray<double>& A,const TArray<double>& B)
{
    double Sum=0.;
    for(int32 I=0;I<A.Num();++I)Sum+=A[I]*B[I];
    return Sum;
}
}

FBox ACourseworkVentilation::WindowOpeningBounds(const FWindow& Window) const
{
    FVector Low=Window.ClosedPaneCenter-Window.Extent;
    FVector High=Window.ClosedPaneCenter+Window.Extent;
    constexpr double EdgeClearance=4.;
    Low.X+=EdgeClearance; High.X-=EdgeClearance;
    Low.Z+=EdgeClearance; High.Z-=EdgeClearance;
    const FVector Slide=Window.Travel*FMath::SmoothStep(0.f,1.f,Window.Amount);
    if(Window.Travel.Z>0.)High.Z=Low.Z-2.*EdgeClearance+Slide.Z;
    if(Window.Travel.Z<0.)Low.Z=High.Z+2.*EdgeClearance+Slide.Z;
    if(Window.Travel.X>0.)High.X=Low.X-2.*EdgeClearance+Slide.X;
    if(Window.Travel.X<0.)Low.X=High.X+2.*EdgeClearance+Slide.X;
    High.X=FMath::Min(High.X,Window.ClosedPaneCenter.X+Window.Extent.X-EdgeClearance);
    Low.X=FMath::Max(Low.X,Window.ClosedPaneCenter.X-Window.Extent.X+EdgeClearance);
    High.Z=FMath::Min(High.Z,Window.ClosedPaneCenter.Z+Window.Extent.Z-EdgeClearance);
    Low.Z=FMath::Max(Low.Z,Window.ClosedPaneCenter.Z-Window.Extent.Z+EdgeClearance);
    Low.Y-=2.;
    High.Y+=2.;
    return {Low,High};
}

bool ACourseworkVentilation::WindowApertureIsClear(int32 Index, const FVector& Point,
    const FCollisionQueryParams& Query) const
{
    const auto& Window=Windows[Index];
    if(Window.Target<.5f || !WindowOpeningBounds(Window).IsInsideOrOn(
        Window.FixedTransform.InverseTransformPosition(Point)))return false;
    const FVector Outside=Point-Window.Inward*24.,Inside=Point+Window.Inward*24.;
    // Check the actual pane as well as the scene. A thin mesh can be one-sided.
    if(auto* Sash=Window.Sash.Get())
    {
        FHitResult Hit;
        if(Sash->LineTraceComponent(Hit,Outside,Inside,Query)
            ||Sash->LineTraceComponent(Hit,Inside,Outside,Query))return false;
    }
    for(const double Offset:{-2.,0.,2.})
        if(!SegmentClear(Outside+FVector(0,0,Offset),Inside+FVector(0,0,Offset),Query))return false;
    return true;
}

void ACourseworkVentilation::RebuildAirfield()
{
    bFieldDirty=false;
    FieldAge=0.f;
    if(FieldOpenings.IsEmpty())
    {
        for(auto& Frame:FieldFrames)Frame={};
        return;
    }

    uint32 State=0;
    for(const auto& Door:Doors)
        State=State*5u+FMath::Min(4,FMath::FloorToInt(Door.Amount*5.f));
    const auto Query=AirPathQuery();
    if(State!=FieldDoorState)
    {
        FieldDoorState=State;
        for(int32 Floor=0;Floor<2;++Floor)BuildFieldTopology(Floor,Query);
    }
    for(int32 Floor=0;Floor<2;++Floor)SolveFieldFloor(Floor,Query);
}

void ACourseworkVentilation::BuildFieldTopology(int32 Floor,const FCollisionQueryParams& Query)
{
    auto& Grid=FieldTopology[Floor];
    Grid.Neighbors.Init(FIntVector4(-1,-1,-1,-1),Cells);
    Grid.Components.Init(INDEX_NONE,Cells);
    Grid.ComponentCount=0;
    for(int32 I=0;I<Cells;++I)
    {
        const auto Origin=CellCenter(I,Floor);
        for(const int32 Direction:{0,2})
        {
            const auto Axis=Axes[Direction];
            const int32 Next=CellAt(I%NX+int32(Axis.X),I/NX+int32(Axis.Y));
            if(Next!=INDEX_NONE&&SegmentClear(Origin,CellCenter(Next,Floor),Query))
            {
                Grid.Neighbors[I][Direction]=Next;
                Grid.Neighbors[Next][Direction+1]=I;
            }
        }
    }
    for(int32 I=0;I<Cells;++I)
    {
        if(Grid.Components[I]!=INDEX_NONE)continue;
        TArray<int32> Region={I};
        const int32 Component=Grid.ComponentCount++;
        Grid.Components[I]=Component;
        for(int32 Head=0;Head<Region.Num();++Head)
            for(int32 D=0;D<4;++D)
            {
                const int32 Next=Grid.Neighbors[Region[Head]][D];
                if(Next!=INDEX_NONE&&Grid.Components[Next]==INDEX_NONE)
                {
                    Grid.Components[Next]=Component;
                    Region.Add(Next);
                }
            }
    }
}

void ACourseworkVentilation::SolveFieldFloor(int32 Floor,const FCollisionQueryParams& Query)
{
    auto& Frame=FieldFrames[Floor];
    FFieldFrame Result;
    const auto& Grid=FieldTopology[Floor];
    TArray<double> Sources, Sinks;
    Sources.Init(0.,Cells);
    Sinks.Init(0.,Cells);
    TArray<FVector2D> Driving;
    Driving.Init(FVector2D::ZeroVector,Cells);
    struct FWindowConnection
    {
        int32 Window,Cell;
        FVector Aperture;
        float Flux;
        bool bEntering;
    };
    TArray<FWindowConnection> Connections;
    int32 Ports=0;

    for(const auto& Opening:FieldOpenings)
    {
        if(int32(Opening.Center.Z>=315.)!=Floor)continue;
        const FVector2D Normal(Opening.Inward.X,Opening.Inward.Y);
        const FVector2D Tangent(-Normal.Y,Normal.X);
        struct FPortCell { int32 Index; double Weight, Lateral; FVector Aperture; };
        TArray<FPortCell,TInlineAllocator<16>> Mouth;
        const bool bWindow=Windows.IsValidIndex(Opening.Window);
        const auto* Window=bWindow?&Windows[Opening.Window]:nullptr;
        const FBox Bounds=bWindow?WindowOpeningBounds(*Window):FBox(ForceInit);
        if(Window && (Window->Target<.5f || Bounds.Min.X>=Bounds.Max.X || Bounds.Min.Z>=Bounds.Max.Z))continue;
        for(int32 I=0;I<Cells;++I)
        {
            const FVector Center=CellCenter(I,Floor);
            const FVector2D Offset(Center-Opening.Center);
            const double Depth=FVector2D::DotProduct(Offset,Normal);
            const double Side=FVector2D::DotProduct(Offset,Tangent);
            if(Depth<6.||Depth>100.||FMath::Abs(Side)>Opening.HalfWidth+22.)continue;
            if(Grid.Neighbors[I]==FIntVector4(-1,-1,-1,-1))continue;
            FVector Aperture=Opening.Center+
                FVector(Tangent*FMath::Clamp(Side,-Opening.HalfWidth*.64,Opening.HalfWidth*.64),0.);
            if(Window)
            {
                auto Local=Window->FixedTransform.InverseTransformPosition(Aperture);
                Local.X=FMath::Clamp(Local.X,Bounds.Min.X,Bounds.Max.X);
                Local.Z=Bounds.GetCenter().Z;
                if(Window->Angle>0.)Local.Z=FMath::Lerp(Bounds.Min.Z,Bounds.Max.Z,.15);
                Aperture=Window->FixedTransform.TransformPosition(Local);
                if(Depth<36.||!WindowApertureIsClear(Opening.Window,Aperture,Query)
                    ||!SegmentClear(Aperture+Opening.Inward*24.,Center,Query))continue;
            }
            else if(!SegmentClear(Aperture+Opening.Inward*12.,Center,Query)
                &&!SegmentClear(Opening.Center+Opening.Inward*18.,Center,Query))continue;
            Mouth.Add({I,1./(28.+Depth+FMath::Abs(Side)*.7),Side,Aperture});
        }
        if(Mouth.IsEmpty())continue;
        ++Ports;
        double Weight=0.;
        for(const auto& Cell:Mouth)Weight+=Cell.Weight;
        if(FMath::Abs(Opening.Flow)>.006f)
        {
            auto& Boundary=Opening.Flow>0?Sources:Sinks;
            for(const auto& Cell:Mouth)
            {
                const double Amount=FMath::Abs(Opening.Flow)*Cell.Weight/Weight;
                Boundary[Cell.Index]+=Amount;
                Driving[Cell.Index]+=Normal*(Opening.Flow>0?Amount:-Amount);
                if(Window)Connections.Add({Opening.Window,Cell.Index,Cell.Aperture,float(Amount),Opening.Flow>0});
            }
        }
        else
        {
            // Single-sided mixing is a weak opposed flux across the aperture.
            double Left=0.,Right=0.;
            for(const auto& Cell:Mouth)(Cell.Lateral<0.?Left:Right)+=Cell.Weight;
            if(Left<=0.||Right<=0.)continue;
            for(const auto& Cell:Mouth)
            {
                const bool In=Cell.Lateral<0.;
                const double Amount=.055*Opening.Conductance*Cell.Weight/(In?Left:Right);
                (In?Sources:Sinks)[Cell.Index]+=Amount;
                Driving[Cell.Index]+=Normal*(In?Amount:-Amount);
                if(Window)Connections.Add({Opening.Window,Cell.Index,Cell.Aperture,float(Amount),In});
            }
        }
    }
    if(!Ports){Frame=MoveTemp(Result);return;}

    // Match source and sink flux separately inside each connected domain.
    TArray<double> TotalIn,TotalOut;
    TotalIn.Init(0.,Grid.ComponentCount);TotalOut.Init(0.,Grid.ComponentCount);
    for(int32 I=0;I<Cells;++I)
    {
        const int32 Region=Grid.Components[I];
        TotalIn[Region]+=Sources[I];TotalOut[Region]+=Sinks[I];
    }
    TArray<double> Potential,Diagonal,Residual,Direction,Image,Preconditioned;
    for(auto* Array:{&Potential,&Diagonal,&Residual,&Direction,&Image,&Preconditioned})Array->Init(0.,Cells);
    for(int32 I=0;I<Cells;++I)
    {
        const int32 Region=Grid.Components[I];
        const double In=TotalIn[Region],Out=TotalOut[Region],Flow=FMath::Min(In,Out);
        if(Flow<1.e-6)continue;
        for(int32 D=0;D<4;++D)Diagonal[I]+=Grid.Neighbors[I][D]!=INDEX_NONE?1.:0.;
        if(Diagonal[I]<=0.)continue;
        Residual[I]=Sources[I]*Flow/In-Sinks[I]*Flow/Out;
        Direction[I]=Residual[I]/Diagonal[I];
    }
    // Cell-centred potential with face fluxes, following the pressure/flux
    // discretisation in Bridson and Müller-Fischer, SIGGRAPH 2007, chapter 4.
    // Jacobi-preconditioned conjugate gradient on the zero-mean Neumann system.
    double RZ=Dot(Residual,Direction);
    const double InitialNorm=Dot(Residual,Residual);
    for(int32 Iter=0;Iter<240&&RZ>1.e-18;++Iter)
    {
        for(int32 I=0;I<Cells;++I)
        {
            double Value=Diagonal[I]*Direction[I];
            if(Diagonal[I]>0.)for(int32 D=0;D<4;++D)
            {
                const int32 J=Grid.Neighbors[I][D];
                if(J!=INDEX_NONE)Value-=Direction[J];
            }
            Image[I]=Value;
        }
        const double Curvature=Dot(Direction,Image);
        if(Curvature<=1.e-19)break;
        const double Alpha=RZ/Curvature;
        for(int32 I=0;I<Cells;++I)
        {
            Potential[I]+=Alpha*Direction[I];
            Residual[I]-=Alpha*Image[I];
            Preconditioned[I]=Diagonal[I]>0.?Residual[I]/Diagonal[I]:0.;
        }
        if(Dot(Residual,Residual)<=FMath::Max(1.e-16,InitialNorm*1.e-10))break;
        const double NextRZ=Dot(Residual,Preconditioned);
        const double Beta=NextRZ/RZ;
        for(int32 I=0;I<Cells;++I)Direction[I]=Preconditioned[I]+Beta*Direction[I];
        RZ=NextRZ;
    }
    Result.Residual=InitialNorm>0.?float(FMath::Sqrt(Dot(Residual,Residual)/InitialNorm)):0.f;
    if(InitialNorm<=1.e-16||!FMath::IsFinite(Result.Residual)||Result.Residual>.003f)
    {Frame=MoveTemp(Result);return;}

    TArray<FVector2D> Velocity;
    Velocity.Init(FVector2D::ZeroVector,Cells);
    double MaxSpeed=0.;
    for(int32 I=0;I<Cells;++I)
    {
        if(Diagonal[I]<=0.)continue;
        for(int32 D=0;D<4;++D)
        {
            const int32 J=Grid.Neighbors[I][D];
            if(J!=INDEX_NONE)Velocity[I]+=Axes[D]*(Potential[I]-Potential[J])*.5;
        }
        const int32 Region=Grid.Components[I];
        const double In=TotalIn[Region],Out=TotalOut[Region];
        Velocity[I]+=Driving[I]*.40*(FMath::Min(In,Out)/FMath::Max(In,Out));
        MaxSpeed=FMath::Max(MaxSpeed,Velocity[I].Size());
    }
    if(MaxSpeed<=1.e-7){Frame=MoveTemp(Result);return;}

    auto VelocityAt=[&](const FVector& Position)
    {
        const double X=(Position.X-MinX)/Step,Y=(Position.Y-MinY)/Step;
        const int32 IX=FMath::FloorToInt(X),IY=FMath::FloorToInt(Y);
        const int32 Near=CellAt(FMath::RoundToInt(X),FMath::RoundToInt(Y));
        if(Near==INDEX_NONE)return FVector2D::ZeroVector;
        FVector2D V=FVector2D::ZeroVector;
        double Weights=0.;
        for(int32 DY=0;DY<=1;++DY)for(int32 DX=0;DX<=1;++DX)
        {
            const int32 J=CellAt(IX+DX,IY+DY);
            if(J==INDEX_NONE||Grid.Components[J]!=Grid.Components[Near])continue;
            if(J!=Near&&!SegmentClear(Position,CellCenter(J,Floor),Query))continue;
            const double W=(1.-FMath::Abs(X-(IX+DX)))*(1.-FMath::Abs(Y-(IY+DY)));
            V+=W*Velocity[J];Weights+=W;
        }
        if(Weights<=1.e-6)return FVector2D::ZeroVector;
        V/=Weights;
        const double Relative=V.Size()/MaxSpeed;
        return Relative>.024?V.GetSafeNormal()*(28.+120.*FMath::Sqrt(Relative)):FVector2D::ZeroVector;
    };

    // Fixed, spatially distributed seeds create short streaks throughout the
    // active rooms. Midpoint integration lets the grid pick their trajectories.
    const double Threshold=MaxSpeed*.035;
    for(int32 I=0;I<Cells;++I)
    {
        if(Velocity[I].Size()<Threshold)continue;
        ++Result.ActiveCells;
        const FIntPoint Q(FMath::RoundToInt(Velocity[I].X/MaxSpeed*1000.),FMath::RoundToInt(Velocity[I].Y/MaxSpeed*1000.));
        Result.Signature=HashCombineFast(Result.Signature,HashCombineFast(GetTypeHash(I),GetTypeHash(Q)));
    }
    FRandomStream Random(317+Floor);
    auto ExtendTrail=[&](TArray<FVector>& Points,FVector Position,int32 Count,double Direction)
    {
        for(int32 Sample=0;Sample<Count;++Sample)
        {
            const FVector V(VelocityAt(Position),0.);
            if(V.IsNearlyZero())break;
            const FVector Mid=Position+V*(TraceStep*.5*Direction);
            if(!SegmentClear(Position,Mid,Query))break;
            const FVector2D MidVelocity=VelocityAt(Mid);
            const FVector Next=Position+FVector(MidVelocity,0.)*(TraceStep*Direction);
            if(MidVelocity.IsNearlyZero()||!SegmentClear(Position,Next,Query))break;
            Points.Add(Next);
            Position=Next;
        }
    };
    for(int32 Y=0;Y<NY;Y+=3)for(int32 X=0;X<NX;X+=3)
    {
        const int32 I=CellAt(FMath::Min(X+Random.RandRange(0,2),NX-1),FMath::Min(Y+Random.RandRange(0,2),NY-1));
        const double Relative=Velocity[I].Size()/MaxSpeed;
        if(Relative<.035)continue;
        FFieldTrail Trail;
        Trail.Strength=float(FMath::Clamp(FMath::Sqrt(Relative),0.,1.));
        Trail.Phase=Random.FRandRange(0.f,3.7f);
        const FVector Position=CellCenter(I,Floor);
        Trail.Points.Add(Position);
        ExtendTrail(Trail.Points,Position,29,1.);
        if(Trail.Points.Num()<5)continue;
        Trail.TravelTime=(Trail.Points.Num()-1)*TraceStep;
        Result.Trails.Add(MoveTemp(Trail));
    }
    // Connect each window to an interior sample with a level crossing first.
    // The climb is entirely inside the room. Outlet traces use the reverse path.
    Connections.Sort([](const auto& A,const auto& B){return A.Flux>B.Flux;});
    TArray<uint8> Emitted;
    Emitted.Init(0,Windows.Num());
    int32 WindowTrails=0;
    for(const auto& Connection:Connections)
    {
        const uint8 DirectionBit=Connection.bEntering?1:2;
        if(Emitted[Connection.Window]&DirectionBit)continue;
        const auto& Window=Windows[Connection.Window];
        const FVector Inward=Window.Inward;
        const FVector Mouth=Connection.Aperture;
        const FVector Start=Mouth-Inward*24.;
        const FVector Inside=Mouth+Inward*24.;
        const FVector End=CellCenter(Connection.Cell,Floor);
        const double Reach=FVector::Dist2D(Inside,End);
        const FVector C1=Inside+Inward*(Reach*.52);
        const FVector C2=End-(End-Inside).GetSafeNormal2D()*(Reach*.30);
        FFieldTrail Trail;
        Trail.Window=Connection.Window;
        Trail.Aperture=Mouth;
        Trail.bEntering=Connection.bEntering;
        Trail.Strength=float(FMath::Clamp(FMath::Sqrt(Velocity[Connection.Cell].Size()/MaxSpeed),.25,1.));
        for(int32 I=0;I<4;++I)Trail.Points.Add(FMath::Lerp(Start,Inside,I/3.));
        const int32 Steps=FMath::Max(4,FMath::CeilToInt(FVector::Dist(Inside,End)/12.));
        bool bClear=true;
        for(int32 I=1;I<=Steps;++I)
        {
            const double T=double(I)/Steps;
            const FVector A=FMath::Lerp(Inside,C1,T),B=FMath::Lerp(C1,C2,T),C=FMath::Lerp(C2,End,T);
            const FVector Next=FMath::Lerp(FMath::Lerp(A,B,T),FMath::Lerp(B,C,T),T);
            if(!SegmentClear(Trail.Points.Last(),Next,Query)){bClear=false;break;}
            Trail.Points.Add(Next);
        }
        if(!bClear)continue;
        ExtendTrail(Trail.Points,End,12,Connection.bEntering?1.:-1.);
        if(!Connection.bEntering)Algo::Reverse(Trail.Points);
        Trail.TravelTime=(Trail.Points.Num()-1)*TraceStep;
        Trail.Phase=Random.FRandRange(0.f,Trail.TravelTime);
        Result.Trails.Add(MoveTemp(Trail));
        Emitted[Connection.Window]|=DirectionBit;
        ++WindowTrails;
    }
    UE_LOG(LogTemp,Display,TEXT("AIR_FIELD floor=%d ports=%d active=%d trails=%d residual=%.6f signature=%u window_trails=%d"),
        Floor,Ports,Result.ActiveCells,Result.Trails.Num(),Result.Residual,Result.Signature,WindowTrails);
    Frame=MoveTemp(Result);
}

bool ACourseworkVentilation::CheckFieldCoverage(int32 Floor)const
{
    const auto& Field=FieldFrames[Floor];
    return Field.ActiveCells>=45&&Field.Trails.Num()>=8&&Field.Residual<.003f;
}

bool ACourseworkVentilation::CheckFieldTraces()const
{
    const auto Query=AirPathQuery();
    for(const auto& Field:FieldFrames)for(const auto& Trail:Field.Trails)
        for(int32 I=1;I<Trail.Points.Num();++I)
            if(!SegmentClear(Trail.Points[I-1],Trail.Points[I],Query))return false;
    return true;
}

bool ACourseworkVentilation::CheckLowerWindowTransitions(int32 Room) const
{
    const auto Query=AirPathQuery();
    bool bInlet=false,bOutlet=false;
    for(const auto& Field:FieldFrames)for(const auto& Trail:Field.Trails)
    {
        if(Trail.Window==INDEX_NONE)continue;
        const auto& Window=Windows[Trail.Window];
        if(Window.Room!=Room||Window.Travel.Z<=0.)continue;
        if(!WindowApertureIsClear(Trail.Window,Trail.Aperture,Query))return false;
        const auto& Outside=Trail.bEntering?Trail.Points[0]:Trail.Points.Last();
        const auto& Inside=Trail.bEntering?Trail.Points.Last():Trail.Points[0];
        if(!FMath::IsNearlyEqual(Outside.Z,Trail.Aperture.Z,.01)||Inside.Z<=Outside.Z+20.)return false;
        if(Trail.bEntering)bInlet=true;else bOutlet=true;
    }
    return bInlet&&bOutlet;
}

uint32 ACourseworkVentilation::GetFieldSignature(int32 Floor)const
{
    return FieldFrames[Floor].Signature;
}
