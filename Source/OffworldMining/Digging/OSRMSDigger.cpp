#include "OSRMSDigger.h"
#include "OSRMSDigManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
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
	SetActorLocationAndRotation(OSRMSAsteroidCentreWorldCm() + Meters * 100.0, Rotation);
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