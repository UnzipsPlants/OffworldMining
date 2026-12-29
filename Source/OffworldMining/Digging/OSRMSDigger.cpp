#include "OSRMSDigger.h"
#include "OSRMSDigManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Math/RotationMatrix.h"
#include "UObject/ConstructorHelpers.h"
#include "OSRMSDevStats.h"

AOSRMSDigger::AOSRMSDigger()
{
	PrimaryActorTick.bCanEverTick = true;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	RootComponent = Body;
	if (CubeFinder.Succeeded())
	{
		Body->SetStaticMesh(CubeFinder.Object);
	}
	Body->SetMobility(EComponentMobility::Movable);
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	// The cube is 1 m; the Digger is 2.5 m long, 1 m wide and 1 m high.
	Body->SetRelativeScale3D(FVector(2.5, 1.0, 1.0));
}

void AOSRMSDigger::Init(AOSRMSDigManager* InManager, const FVector& StartMeters)
{
	Manager = InManager;
	State = EOSRMSDiggerState::Idle;
	bHasPath = false;
	const FOSRMSPathPoint Start = OSRMSSurfacePath::SnapToSurface(OSRMSGetDebugVoxelWorld(), StartMeters);
	SurfaceNormal = Start.Normal;
	SetPose(Start.Position, FVector(1.0, 0.0, 0.0));
}

const TCHAR* AOSRMSDigger::GetStateText() const
{
	switch (State)
	{
	case EOSRMSDiggerState::Idle:            return TEXT("idle");
	case EOSRMSDiggerState::MovingToTarget:  return TEXT("walking to block");
	case EOSRMSDiggerState::Digging:         return TEXT("digging");
	default:                                 return TEXT("carrying load away");
	}
}

int32 AOSRMSDigger::GetLoadTotal() const
{
	int32 Total = 0;
	for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
	{
		Total += Load[i];
	}
	return Total;
}

void AOSRMSDigger::SetPose(const FVector& Meters, const FVector& LookDirection)
{
	PositionMeters = Meters;
	const FVector Shown = Meters + SurfaceNormal * Lift;
	if (OSRMSDevIsolateNoTransform() && !GetActorLocation().IsNearlyZero())
	{
		return;
	}

	// The body lies flat against the surface and looks in the walking direction.
	const FVector Up = SurfaceNormal;
	FVector Forward = LookDirection - Up * FVector::DotProduct(LookDirection, Up);
	if (!Forward.Normalize())
	{
		Forward = FVector::VectorPlaneProject(GetActorForwardVector(), Up).GetSafeNormal();
	}
	FRotator Rotation = GetActorRotation();
	if (!Forward.IsNearlyZero())
	{
		Rotation = FRotationMatrix::MakeFromXZ(Forward, Up).Rotator();
	}
	SetActorLocationAndRotation(OSRMSAsteroidCentreWorldCm() + Shown * 100.0, Rotation);
}

bool AOSRMSDigger::IsWalking() const
{
	return !bWaiting && (State == EOSRMSDiggerState::MovingToTarget || State == EOSRMSDiggerState::MovingToDropoff);
}

// The first other Digger that stands on the next few meters of the route.
AOSRMSDigger* AOSRMSDigger::FindBlocker() const
{
	UWorld* World = GetWorld();
	if (!World || PathIndex >= Path.Num())
	{
		return nullptr;
	}
	const FVector Ahead = (Path[FMath::Min(PathIndex + 1, Path.Num() - 1)].Position - PositionMeters).GetSafeNormal();
	for (TActorIterator<AOSRMSDigger> It(World); It; ++It)
	{
		AOSRMSDigger* Other = *It;
		const FVector Delta = Other->PositionMeters - PositionMeters;
		if (Other == this || Delta.SizeSquared() > 3.5 * 3.5 || FVector::DotProduct(Delta, Ahead) <= 0.0)
		{
			continue;
		}
		FVector From = PositionMeters;
		double Travelled = 0.0;
		for (int32 i = PathIndex; i < Path.Num() && Travelled < 3.5; ++i)
		{
			const FVector To = Path[i].Position;
			if (FMath::PointDistToSegment(Other->PositionMeters, From, To) < 1.0)
			{
				return Other;
			}
			Travelled += FVector::Dist(From, To);
			From = To;
		}
	}
	return nullptr;
}

// True while another Digger is walking over this one.
bool AOSRMSDigger::IsCarriedOver() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	for (TActorIterator<AOSRMSDigger> It(World); It; ++It)
	{
		const AOSRMSDigger* Other = *It;
		if (Other != this && Other->PassTarget.Get() == this && Other->Lift > 0.1
			&& FVector::DistSquared(Other->PositionMeters, PositionMeters) < 2.6 * 2.6)
		{
			return true;
		}
	}
	return false;
}

// Passing needs a passage of at least 2 m: the cell above the other Digger must be free.
bool AOSRMSDigger::HasHeadroomOver(const AOSRMSDigger& Other) const
{
	const FVector Above = Other.PositionMeters + Other.SurfaceNormal * 1.0;
	const FOSRMSBlockCoord Cell(FMath::FloorToInt32(Above.X), FMath::FloorToInt32(Above.Y), FMath::FloorToInt32(Above.Z));
	return OSRMSGetDebugVoxelWorld().GetSurfaceField(Cell) < 0.5;
}

bool AOSRMSDigger::MayClimbOver(const AOSRMSDigger& Other) const
{
	// A Digger that stands still can only be passed by the walking one.
	if (!Other.IsWalking())
	{
		return true;
	}
	// Walking the same way: follow instead of riding along on top.
	if (FVector::DotProduct(Heading, Other.Heading) > 0.5)
	{
		return false;
	}
	const bool bLoaded = GetLoadTotal() > 0;
	const bool bOtherLoaded = Other.GetLoadTotal() > 0;
	if (bLoaded != bOtherLoaded)
	{
		return !bLoaded; // the empty one goes over the loaded one
	}
	return GetUniqueID() < Other.GetUniqueID();
}

bool AOSRMSDigger::CheckOtherDiggers(const FVector& Goal, double Dt)
{
	bWaiting = false;
	if (IsCarriedOver())
	{
		bWaiting = true;
		return false;
	}

	AOSRMSDigger* Blocker = FindBlocker();
	if (!Blocker)
	{
		StuckSeconds = 0.0;
		return true;
	}
	if (Blocker == PassTarget.Get())
	{
		return true;
	}

	// First look for room to go around.
	if (ReplanCooldown <= 0.0)
	{
		ReplanCooldown = 2.0;
		TArray<FVector> Avoid;
		for (TActorIterator<AOSRMSDigger> It(GetWorld()); It; ++It)
		{
			if (*It != this)
			{
				Avoid.Add(It->PositionMeters);
			}
		}
		TArray<FOSRMSPathPoint> Around;
		if (OSRMSSurfacePath::FindPath(OSRMSGetDebugVoxelWorld(), PositionMeters, Goal, Around, &Avoid))
		{
			Path = MoveTemp(Around);
			PathIndex = Path.Num() > 1 ? 1 : 0;
		}
		Blocker = FindBlocker();
		if (!Blocker)
		{
			return true;
		}
	}

	if (HasHeadroomOver(*Blocker) && Blocker->Lift < 0.1 && Blocker->PassTarget.Get() != this && MayClimbOver(*Blocker))
	{
		PassTarget = Blocker;
		return true;
	}

	bWaiting = true;
	// Temporary safety: two Diggers that cannot pass each other would otherwise wait forever.
	if (Blocker->bWaiting || Blocker->State == EOSRMSDiggerState::Idle)
	{
		StuckSeconds += Dt;
		if (StuckSeconds > 20.0)
		{
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Digger: blocked for 20 s, passing through."));
			StuckSeconds = 0.0;
			bWaiting = false;
			return true;
		}
	}
	return false;
}

void AOSRMSDigger::UpdateLift(double Dt)
{
	double Wanted = 0.0;
	if (const AOSRMSDigger* Other = PassTarget.Get())
	{
		const double Distance = FVector::Dist(PositionMeters, Other->PositionMeters);
		if (Distance < 3.5)
		{
			Wanted = 1.05 * FMath::Clamp(3.5 - Distance, 0.0, 1.0);
		}
		else
		{
			PassTarget.Reset();
		}
	}
	const double NewLift = FMath::FInterpConstantTo(Lift, Wanted, Dt, 3.0);
	if (!FMath::IsNearlyEqual(NewLift, Lift))
	{
		Lift = NewLift;
		SetPose(PositionMeters, Heading);
	}
}

bool AOSRMSDigger::MoveTowards(const FVector& Goal, double Dt)
{
	if (!bHasPath || !PathGoal.Equals(Goal))
	{
		const FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
		if (!OSRMSSurfacePath::FindPath(World, PositionMeters, Goal, Path))
		{
			// No route found: walk straight, so the Digger does not get stuck.
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Digger: no surface route found, walking straight."));
			Path.Reset();
			Path.Add(OSRMSSurfacePath::SnapToSurface(World, Goal));
		}
		PathIndex = 0;
		PathGoal = Goal;
		bHasPath = true;
	}

	if (!CheckOtherDiggers(Goal, Dt))
	{
		return false;
	}

	double Step = MoveSpeedMetersPerSecond * Dt;
	FVector Position = PositionMeters;
	FVector Look = GetActorForwardVector();
	while (PathIndex < Path.Num())
	{
		const FOSRMSPathPoint& Point = Path[PathIndex];
		const FVector Delta = Point.Position - Position;
		const double Distance = Delta.Size();
		if (Distance > KINDA_SMALL_NUMBER)
		{
			Look = Delta;
			Heading = Delta / Distance;
		}
		if (Distance <= Step)
		{
			Step -= Distance;
			Position = Point.Position;
			SurfaceNormal = Point.Normal;
			++PathIndex;
			continue;
		}
		Position += Delta / Distance * Step;
		SurfaceNormal = FMath::Lerp(SurfaceNormal, Point.Normal, Step / Distance).GetSafeNormal(UE_SMALL_NUMBER, Point.Normal);
		break;
	}
	SetPose(Position, Look);

	if (PathIndex >= Path.Num())
	{
		bHasPath = false;
		return true;
	}
	return false;
}

void AOSRMSDigger::FinishDig(AOSRMSDigManager* Mgr)
{
	FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
	const FOSRMSBlockComposition C = World.GetComposition(Target);
	if (World.RemoveBlock(Target))
	{
		int32 Amounts[OSRMSVoxelConstants::ResourceCount];
		C.GetAmounts(Amounts);
		for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
		{
			Load[i] += Amounts[i];
		}
		Mgr->OnBlockDug(Target);

		// The rock under the Digger may be gone now.
		const FOSRMSPathPoint Hold = OSRMSSurfacePath::SnapToSurface(World, PositionMeters);
		SurfaceNormal = Hold.Normal;
		SetPose(Hold.Position, GetActorForwardVector());
	}
	else
	{
		Mgr->ReleaseTarget(Target);
	}
	State = EOSRMSDiggerState::Idle;
}

void AOSRMSDigger::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	FOSRMSDevCounters& DevCounters = OSRMSGetDevCounters();
	FOSRMSDevTimer DevTimer(DevCounters.DiggerTickSeconds);
	++DevCounters.DiggerTicks;
	if (OSRMSDevIsolateNoDiggerTick())
	{
		return;
	}

	AOSRMSDigManager* Mgr = Manager.Get();
	if (!Mgr)
	{
		return;
	}
	const double Dt = double(DeltaSeconds) * double(Mgr->GetTimeScale());
	ReplanCooldown -= double(DeltaSeconds);
	if (State == EOSRMSDiggerState::Idle || State == EOSRMSDiggerState::Digging)
	{
		bWaiting = false;
	}
	UpdateLift(Dt);

	switch (State)
	{
	case EOSRMSDiggerState::Idle:
	{
		if (GetLoadTotal() >= CapacityE)
		{
			State = EOSRMSDiggerState::MovingToDropoff;
			break;
		}
		FOSRMSBlockCoord Block;
		FVector Stand;
		if (Mgr->RequestTarget(PositionMeters, Block, Stand))
		{
			Target = Block;
			StandMeters = Stand;
			State = EOSRMSDiggerState::MovingToTarget;
		}
		else if (GetLoadTotal() > 0)
		{
			State = EOSRMSDiggerState::MovingToDropoff;
		}
		break;
	}
	case EOSRMSDiggerState::MovingToTarget:
	{
		if (MoveTowards(StandMeters, Dt))
		{
			DigProgress = 0.0;
			State = EOSRMSDiggerState::Digging;
		}
		break;
	}
	case EOSRMSDiggerState::Digging:
	{
		DigProgress += Dt;
		const FVector TargetCentre(double(Target.X) + 0.5, double(Target.Y) + 0.5, double(Target.Z) + 0.5);
		SetPose(PositionMeters, TargetCentre - PositionMeters);
		if (DigProgress >= DigSecondsPerBlock)
		{
			FinishDig(Mgr);
		}
		break;
	}
	case EOSRMSDiggerState::MovingToDropoff:
	{
		if (MoveTowards(Mgr->GetDropoffMeters(), Dt))
		{
			Mgr->Deliver(Load);
			for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
			{
				Load[i] = 0;
			}
			State = EOSRMSDiggerState::Idle;
		}
		break;
	}
	}
}