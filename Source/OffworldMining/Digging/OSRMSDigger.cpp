#include "OSRMSDigger.h"
#include "OSRMSDigManager.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/BlendSpace.h"
#include "AnimationRuntime.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "Math/RandomStream.h"
#include "Math/RotationMatrix.h"
#include "UObject/ConstructorHelpers.h"
#include "OSRMSDevStats.h"

namespace
{
	bool IsSolidCell(const FOSRMSVoxelWorld& World, const FIntVector& C)
	{
		return World.GetSurfaceField(FOSRMSBlockCoord(C.X, C.Y, C.Z)) >= 0.5;
	}

	FIntVector CellAt(const FVector& P)
	{
		return FIntVector(FMath::FloorToInt32(P.X), FMath::FloorToInt32(P.Y), FMath::FloorToInt32(P.Z));
	}

	// The route ends in the middle of a block cell. Add the exact goal, so the Digger stops at the right distance.
	void AppendExactGoal(const FOSRMSVoxelWorld& World, const FVector& Goal, TArray<FOSRMSPathPoint>& Path)
	{
		const FOSRMSPathPoint End = OSRMSSurfacePath::SnapToSurface(World, Goal);
		if (Path.Num() == 0 || FVector::DistSquared(Path.Last().Position, End.Position) > 1.5 * 1.5)
		{
			return;
		}
		while (Path.Num() > 1 && FVector::DistSquared(Path.Last().Position, End.Position) < 0.75 * 0.75)
		{
			Path.Pop();
		}
		Path.Add(End);
	}

	// Same blending with the neighbouring blocks as OSRMSVoxelMesher, so the claws follow the terrain that is drawn.
	constexpr double VisibleSelfWeight = 0.85;

	// Shared by all Diggers, so every block is only calculated once.
	TMap<FIntVector, float> GRawField;
	TMap<FIntVector, float> GVisibleField;
	int32 GFieldVersion = INDEX_NONE;

	void ClearGroundCache()
	{
		GRawField.Reset();
		GVisibleField.Reset();
	}

	float RawFieldAt(const FOSRMSVoxelWorld& World, const FIntVector& C)
	{
		if (const float* Found = GRawField.Find(C))
		{
			return *Found;
		}
		const float Value = float(World.GetSurfaceField(FOSRMSBlockCoord(C.X, C.Y, C.Z)));
		GRawField.Add(C, Value);
		return Value;
	}

	float VisibleFieldAt(const FOSRMSVoxelWorld& World, const FIntVector& C)
	{
		if (const float* Found = GVisibleField.Find(C))
		{
			return *Found;
		}
		double Sum = 0.0;
		for (int32 X = -1; X <= 1; ++X)
		{
			for (int32 Y = -1; Y <= 1; ++Y)
			{
				for (int32 Z = -1; Z <= 1; ++Z)
				{
					if (X != 0 || Y != 0 || Z != 0)
					{
						Sum += RawFieldAt(World, C + FIntVector(X, Y, Z));
					}
				}
			}
		}
		const float Value = float(VisibleSelfWeight * RawFieldAt(World, C) + (1.0 - VisibleSelfWeight) * Sum / 26.0);
		GVisibleField.Add(C, Value);
		return Value;
	}

	bool IsInVisibleRock(const FOSRMSVoxelWorld& World, const FVector& P)
	{
		const FVector Q = P - FVector(0.5, 0.5, 0.5);
		const FIntVector Base = CellAt(Q);
		const FVector F = Q - FVector(Base);
		double Value = 0.0;
		for (int32 i = 0; i < 8; ++i)
		{
			const FIntVector D(i & 1, (i >> 1) & 1, (i >> 2) & 1);
			const double Weight = (D.X ? F.X : 1.0 - F.X) * (D.Y ? F.Y : 1.0 - F.Y) * (D.Z ? F.Z : 1.0 - F.Z);
			Value += Weight * VisibleFieldAt(World, Base + D);
		}
		return Value >= 0.5;
	}
}

AOSRMSDigger::AOSRMSDigger()
{
	PrimaryActorTick.bCanEverTick = true;

	static ConstructorHelpers::FObjectFinder<USkeletalMesh> MeshFinder(TEXT("/Game/Blueprints/Digger/Meshes/SK_Digger.SK_Digger"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> WalkFinder(TEXT("/Game/Blueprints/Digger/Meshes/A_Digger_Walk.A_Digger_Walk"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> DrillFinder(TEXT("/Game/Blueprints/Digger/Meshes/A_Digger_DrillSpin.A_Digger_DrillSpin"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> LowerFinder(TEXT("/Game/Blueprints/Digger/Meshes/A_Digger_Lower.A_Digger_Lower"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> LowDrillFinder(TEXT("/Game/Blueprints/Digger/Meshes/A_Digger_DrillSpin_Low.A_Digger_DrillSpin_Low"));
	static ConstructorHelpers::FObjectFinder<UBlendSpace> WalkBlendFinder(TEXT("/Game/Blueprints/Digger/Meshes/BS_Digger_Walk.BS_Digger_Walk"));

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
	Root->SetMobility(EComponentMobility::Movable);

	Mesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Mesh"));
	Mesh->SetupAttachment(Root);
	// The actor is 0.5 m above the surface; the origin of the model is at its feet.
	Mesh->SetRelativeLocation(FVector(0.0, 0.0, -50.0));
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	Intake = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Intake"));
	Intake->SetupAttachment(Mesh);
	Intake->SetMobility(EComponentMobility::Movable);
	Intake->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Intake->SetCastShadow(false);
	Intake->SetVisibility(false);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SparkFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> IntakeMaterialFinder(TEXT("/Game/Blueprints/Digger/Effects/M_Digger_Intake.M_Digger_Intake"));
	if (SparkFinder.Succeeded())
	{
		Intake->SetStaticMesh(SparkFinder.Object);
	}
	if (IntakeMaterialFinder.Succeeded())
	{
		IntakeMaterial = IntakeMaterialFinder.Object;
		Intake->SetMaterial(0, IntakeMaterial);
	}
	if (MeshFinder.Succeeded())
	{
		Mesh->SetSkeletalMesh(MeshFinder.Object);
	}
	if (WalkFinder.Succeeded())
	{
		WalkAnimation = WalkFinder.Object;
	}
	if (DrillFinder.Succeeded())
	{
		DrillAnimation = DrillFinder.Object;
	}
	if (LowerFinder.Succeeded())
	{
		LowerAnimation = LowerFinder.Object;
	}
	if (LowDrillFinder.Succeeded())
	{
		LowDrillAnimation = LowDrillFinder.Object;
	}
	if (WalkBlendFinder.Succeeded())
	{
		WalkBlend = WalkBlendFinder.Object;
	}
}

void AOSRMSDigger::Init(AOSRMSDigManager* InManager, const FVector& StartMeters)
{
	Manager = InManager;
#if WITH_EDITOR
	Mesh->SetUpdateAnimationInEditor(true);
#endif
	if (!Mesh->GetSkeletalMeshAsset() || !WalkAnimation || !DrillAnimation)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("Digger: SK_Digger, A_Digger_Walk or A_Digger_DrillSpin not found in /Game/Blueprints/Digger/Meshes."));
	}
	if (!HasLowDigAnimations())
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("Digger: A_Digger_Lower or A_Digger_DrillSpin_Low not found in /Game/Blueprints/Digger/Meshes."));
	}
	if (!WalkBlend)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("Digger: BS_Digger_Walk not found in /Game/Blueprints/Digger/Meshes."));
	}
	if (!IntakeMaterial)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("Digger: M_Digger_Intake not found in /Game/Blueprints/Digger/Effects."));
	}
	State = EOSRMSDiggerState::Idle;
	DockPhase = EOSRMSDockPhase::None;
	bQueued = false;
	bHasPath = false;
	bLowDig = false;
	LowerTime = 0.0f;
	ClearGroundCache();
	FitEditVersion = INDEX_NONE;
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

bool AOSRMSDigger::FindDigSpot(const FVector& Stand, FVector& OutSpot) const
{
	const FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
	const FIntVector TargetCell(Target.X, Target.Y, Target.Z);
	const FVector Centre(double(Target.X) + 0.5, double(Target.Y) + 0.5, double(Target.Z) + 0.5);
	const FVector Up = OSRMSSurfacePath::SnapToSurface(World, Stand).Normal;
	FVector SideA;
	FVector SideB;
	Up.FindBestAxisVectors(SideA, SideB);

	struct FCandidate
	{
		FVector Position;
		double Score;
	};
	TArray<FCandidate> Candidates;

	// Places where other Diggers stand or are going to dig.
	TArray<FVector> Occupied;
	for (TActorIterator<AOSRMSDigger> It(GetWorld()); It; ++It)
	{
		if (*It == this)
		{
			continue;
		}
		Occupied.Add(It->PositionMeters);
		if (It->State == EOSRMSDiggerState::MovingToTarget)
		{
			Occupied.Add(It->StandMeters);
		}
	}

	// Height of the body centre compared with the block centre: above, level or below.
	const double Heights[3] = { 1.0, 0.0, -1.0 };
	for (const double Height : Heights)
	{
		const double Side = FMath::Sqrt(DigReachMeters * DigReachMeters - Height * Height);
		for (int32 i = 0; i < 16; ++i)
		{
			const double Angle = 2.0 * UE_DOUBLE_PI * double(i) / 16.0;
			const FVector Wanted = Centre + (SideA * FMath::Cos(Angle) + SideB * FMath::Sin(Angle)) * Side + Up * Height;
			const FOSRMSPathPoint Hold = OSRMSSurfacePath::SnapToSurface(World, Wanted);
			if (FVector::DistSquared(Hold.Position, Wanted) > 0.6 * 0.6 || IsSolidCell(World, CellAt(Hold.Position + Hold.Normal * 0.1)))
			{
				continue;
			}
			// Do not pick a spot where this Digger would stand on top of another one.
			if (Occupied.ContainsByPredicate([&Hold](const FVector& Other)
				{
					return FVector::DistSquared(Other, Hold.Position) < FMath::Square(DigSpotSpacingMeters);
				}))
			{
				continue;
			}
			const FVector ToBlock = Centre - Hold.Position;
			const double Distance = ToBlock.Size();
			if (Distance < 1.5 || Distance > 2.05)
			{
				continue;
			}
			const double Pitch = FMath::Asin(FMath::Clamp(FVector::DotProduct(ToBlock / Distance, Hold.Normal), -1.0, 1.0));
			if (FMath::Abs(Pitch) > FMath::DegreesToRadians(MaxDigPitchDegrees))
			{
				continue;
			}
			// No wall between the body and the block. When looking down, check at body height,
			// otherwise the floor in front of the Digger counts as a wall.
			FVector Ahead = ToBlock / Distance;
			if (Pitch < 0.0)
			{
				Ahead = FVector::VectorPlaneProject(Ahead, Hold.Normal).GetSafeNormal();
			}
			bool bFree = true;
			for (double Along = 0.2; Along <= 0.8; Along += 0.2)
			{
				const FIntVector Cell = CellAt(Hold.Position + Hold.Normal * 0.1 + Ahead * Along);
				if (Cell != TargetCell && IsSolidCell(World, Cell))
				{
					bFree = false;
					break;
				}
			}
			if (bFree)
			{
				Candidates.Add({ Hold.Position, FVector::Dist(Hold.Position, PositionMeters) + FMath::Abs(Pitch) });
			}
		}
	}

	Candidates.Sort([](const FCandidate& A, const FCandidate& B) { return A.Score < B.Score; });

	// Only a few route checks, because each search costs calculation time.
	for (int32 i = 0; i < FMath::Min(Candidates.Num(), 3); ++i)
	{
		TArray<FOSRMSPathPoint> Route;
		if (OSRMSSurfacePath::FindPath(World, PositionMeters, Candidates[i].Position, Route) && Route.Num() > 0
			&& FVector::DistSquared(Route.Last().Position, Candidates[i].Position) <= 1.0)
		{
			OutSpot = Candidates[i].Position;
			return true;
		}
	}
	return false;
}

void AOSRMSDigger::AimAtTarget(double Dt)
{
	if (OSRMSDevIsolateNoTransform())
	{
		return;
	}
	const FVector Centre(double(Target.X) + 0.5, double(Target.Y) + 0.5, double(Target.Z) + 0.5);
	// Only turn along the surface. Reaching a lower block is done by the animation.
	const FVector Forward = FVector::VectorPlaneProject(Centre - PositionMeters, SurfaceNormal).GetSafeNormal();
	if (Forward.IsNearlyZero())
	{
		return;
	}
	const FQuat Wanted = FRotationMatrix::MakeFromXZ(Forward, SurfaceNormal).ToQuat();
	SetActorRotation(FMath::QInterpConstantTo(GetActorQuat(), Wanted, float(Dt), float(FMath::DegreesToRadians(AimDegreesPerSecond))));
}

bool AOSRMSDigger::IsWalking() const
{
	return !bWaiting && DockPhase != EOSRMSDockPhase::Unloading && (State == EOSRMSDiggerState::MovingToTarget || State == EOSRMSDiggerState::MovingToDropoff);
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
		if (Other != this && (Other->PassTarget.Get() == this || Other->PreviousPassTarget.Get() == this) && Other->Lift > 0.1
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
	// Queue up behind a Digger that waits for the HIVE connector instead of climbing over it.
	const AOSRMSDigManager* Mgr = Manager.Get();
	if (Mgr && State == EOSRMSDiggerState::MovingToDropoff && Blocker->bQueued && !Mgr->IsDockUser(this))
	{
		bWaiting = true;
		bQueued = true;
		return false;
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
			AppendExactGoal(OSRMSGetDebugVoxelWorld(), Goal, Around);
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
		PreviousPassTarget = PassTarget;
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
	// Forget Diggers that are far behind.
	for (TWeakObjectPtr<AOSRMSDigger>* Slot : { &PassTarget, &PreviousPassTarget })
	{
		const AOSRMSDigger* Other = Slot->Get();
		if (Other && FVector::DistSquared(PositionMeters, Other->PositionMeters) >= 3.5 * 3.5)
		{
			Slot->Reset();
		}
	}

	// Height needed under the front, the middle and the rear of this Digger.
	double Front = 0.0;
	double Middle = 0.0;
	double Rear = 0.0;
	const bool bStanding = State == EOSRMSDiggerState::Digging || State == EOSRMSDiggerState::Idle || bQueued;
	const FVector Forward = GetActorForwardVector();
	for (const AOSRMSDigger* Other : { PassTarget.Get(), PreviousPassTarget.Get() })
	{
		if (!Other || Other->Lift > 0.1)
		{
			continue;
		}
		// A standing Digger only stays up while it really stands on the other one.
		if (bStanding && FVector::DistSquared(PositionMeters, Other->PositionMeters) >= FMath::Square(DigSpotSpacingMeters))
		{
			continue;
		}
		// A Digger a level higher or lower is not underneath.
		const double Apart = FVector::DotProduct(Other->PositionMeters - PositionMeters, SurfaceNormal);
		if (FMath::Abs(Apart) > 0.7)
		{
			continue;
		}
		// High enough for the claws to rest on the sides of the other body (own claws sink ClawSinkMeters).
		const double Height = FMath::Clamp(PassFeetHeightMeters + Other->ShownFit.X + ClawSinkMeters + Apart, 0.0, 1.2);
		const FVector OtherForward = Other->GetActorForwardVector();
		const FVector OtherRight = Other->GetActorRightVector();
		// Points along the own body, from just before the drills to the rear legs.
		for (const double Along : { 1.45, 1.0, 0.5, 0.0, -0.5, -1.0 })
		{
			const FVector ToPoint = PositionMeters + Forward * Along - Other->PositionMeters;
			if (FMath::Abs(FVector::DotProduct(ToPoint, OtherForward)) > 1.25 || FMath::Abs(FVector::DotProduct(ToPoint, OtherRight)) > 0.65)
			{
				continue;
			}
			double& Part = Along > 0.0 ? Front : (Along < 0.0 ? Rear : Middle);
			Part = FMath::Max(Part, Height);
		}
	}

	// The front goes up first and the rear follows; without anything underneath the Digger is pulled down.
	const double Wanted = FMath::Max(Middle, (Front + Rear) * 0.5);
	const double WantedPitch = FMath::Clamp(FMath::RadiansToDegrees(FMath::Atan((Front - Rear) / 2.2)), -MaxPassPitchDegrees, MaxPassPitchDegrees);
	PassBend = FMath::Clamp((Front - FMath::Max(Middle, Rear)) / PassFeetHeightMeters, -1.0, 1.0);
	PassPitch = FMath::FInterpConstantTo(PassPitch, WantedPitch, Dt, 90.0);

	const double NewLift = FMath::FInterpConstantTo(Lift, Wanted, Dt, Wanted > Lift ? LiftUpMetersPerSecond : LiftDownMetersPerSecond);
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
		else
		{
			AppendExactGoal(World, Goal, Path);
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
		// Level the body again. The small part of Heading decides the direction after digging straight down.
		SetPose(Hold.Position, GetActorForwardVector() + Heading * 0.01);
	}
	else
	{
		Mgr->ReleaseTarget(Target);
	}
	State = EOSRMSDiggerState::Idle;
}

void AOSRMSDigger::UpdateDropoff(AOSRMSDigManager* Mgr, double Dt)
{
	bQueued = false;
	switch (DockPhase)
	{
	case EOSRMSDockPhase::None:
	{
		// First come up from the previous block.
		if (LowerTime > 0.0f)
		{
			return;
		}
		if (Mgr->HasDock() && FVector::DistSquared(PositionMeters, Mgr->GetDropoffMeters()) < FMath::Square(DockQueueMeters)
			&& !Mgr->ClaimDock(this))
		{
			bWaiting = true;
			bQueued = true;
			return;
		}
		if (MoveTowards(Mgr->GetDropoffMeters(), Dt))
		{
			UnloadSeconds = 0.0;
			DockPhase = Mgr->HasDock() ? EOSRMSDockPhase::Turning : EOSRMSDockPhase::Unloading;
		}
		break;
	}
	case EOSRMSDockPhase::Turning:
	{
		bWaiting = false;
		if (!Mgr->ClaimDock(this))
		{
			DockPhase = EOSRMSDockPhase::None;
			return;
		}
		// Turn until the nose points away from the HIVE.
		const FVector Nose = FVector::VectorPlaneProject(Mgr->GetDockNose(), SurfaceNormal).GetSafeNormal();
		if (Nose.IsNearlyZero())
		{
			DockPhase = EOSRMSDockPhase::Unloading;
			return;
		}
		const FQuat Wanted = FRotationMatrix::MakeFromXZ(Nose, SurfaceNormal).ToQuat();
		const FQuat Turned = FMath::QInterpConstantTo(GetActorQuat(), Wanted, float(Dt), float(FMath::DegreesToRadians(AimDegreesPerSecond)));
		SetActorRotation(Turned);
		Heading = Nose;
		if (Turned.AngularDistance(Wanted) < 0.03 || OSRMSDevIsolateNoTransform())
		{
			DockStart = PositionMeters;
			DockAlpha = 0.0;
			DockPhase = EOSRMSDockPhase::Backing;
		}
		break;
	}
	case EOSRMSDockPhase::Backing:
	case EOSRMSDockPhase::Leaving:
	{
		const bool bBacking = DockPhase == EOSRMSDockPhase::Backing;
		const FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
		const FVector End = OSRMSSurfacePath::SnapToSurface(World, Mgr->GetDockMeters()).Position;
		const double Length = FMath::Max(FVector::Dist(DockStart, End), 0.01);
		DockAlpha = FMath::Clamp(DockAlpha + (bBacking ? 1.0 : -1.0) * DockSpeedMetersPerSecond * Dt / Length, 0.0, 1.0);
		const FOSRMSPathPoint Hold = OSRMSSurfacePath::SnapToSurface(World, FMath::Lerp(DockStart, End, DockAlpha));
		SurfaceNormal = Hold.Normal;
		SetPose(Hold.Position, Mgr->GetDockNose());
		if (bBacking && DockAlpha >= 1.0)
		{
			DockPhase = EOSRMSDockPhase::Unloading;
		}
		else if (!bBacking && DockAlpha <= 0.0)
		{
			Mgr->ReleaseDock(this);
			DockPhase = EOSRMSDockPhase::None;
			bHasPath = false;
			State = EOSRMSDiggerState::Idle;
		}
		break;
	}
	case EOSRMSDockPhase::Unloading:
	{
		UnloadSeconds += Dt;
		if (UnloadSeconds < UnloadSecondsFullLoad * double(GetLoadTotal()) / double(CapacityE))
		{
			return;
		}
		Mgr->Deliver(Load);
		for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
		{
			Load[i] = 0;
		}
		if (Mgr->HasDock() && Mgr->IsDockUser(this))
		{
			DockPhase = EOSRMSDockPhase::Leaving;
		}
		else
		{
			DockPhase = EOSRMSDockPhase::None;
			State = EOSRMSDiggerState::Idle;
		}
		break;
	}
	}
}

void AOSRMSDigger::UpdateIntake(double Seconds)
{
	bool bActive = IntakeMaterial && State == EOSRMSDiggerState::Digging
		&& (!bLowDig || !HasLowDigAnimations() || LowerTime >= LowerSeconds || Lift >= 0.05);
	const UWorld* World = GetWorld();
	if (bActive && World && World->ViewLocationsRenderedLastFrame.Num() > 0)
	{
		bool bNear = false;
		for (const FVector& View : World->ViewLocationsRenderedLastFrame)
		{
			bNear |= FVector::DistSquared(View, GetActorLocation()) < FMath::Square(GroundFitViewDistanceMeters * 100.0);
		}
		bActive = bNear;
	}
	if (!bActive)
	{
		if (Intake->IsVisible())
		{
			Intake->SetVisibility(false);
		}
		return;
	}
	IntakeTime += Seconds;

	// The emitter moves with the front half: take the change of the spine bone compared with the model pose.
	FTransform RefSpine = FTransform::Identity;
	FTransform Spine = FTransform::Identity;
	if (const USkeletalMesh* Asset = Mesh->GetSkeletalMeshAsset())
	{
		const FReferenceSkeleton& Skeleton = Asset->GetRefSkeleton();
		const int32 Bone = Skeleton.FindBoneIndex(TEXT("spine"));
		if (Bone != INDEX_NONE)
		{
			RefSpine = FAnimationRuntime::GetComponentSpaceTransformRefPose(Skeleton, Bone);
			Spine = Mesh->GetSocketTransform(TEXT("spine"), RTS_Component);
		}
	}
	// Model coordinates in meters (x forward, z up) to component space.
	auto ToMesh = [&](const FVector& Point)
		{
			return Spine.TransformPosition(RefSpine.InverseTransformPosition(Point * 100.0));
		};

	// The cube is 1 m, so the scale of a piece is its size in meters.
	TArray<FTransform> Pieces;
	Pieces.Reserve(96);
	auto AddBar = [&](const FVector& From, const FVector& To, double Thickness)
		{
			const FVector A = ToMesh(From);
			const FVector B = ToMesh(To);
			const FVector Along = B - A;
			Pieces.Emplace(FQuat::FindBetweenNormals(FVector::ForwardVector, Along.GetSafeNormal()), (A + B) * 0.5,
				FVector(Along.Size() / 100.0, Thickness, Thickness));
		};
	// Point around the centre line of the drill heads.
	auto Around = [](double X, double Radius, double Angle)
		{
			return FVector(X, Radius * FMath::Cos(Angle), 0.543 + Radius * FMath::Sin(Angle));
		};

	// Glowing emitter ring.
	constexpr double RingX = 1.198;
	constexpr double RingRadius = 0.034;
	for (int32 i = 0; i < 12; ++i)
	{
		AddBar(Around(RingX, RingRadius, UE_TWO_PI * i / 12.0), Around(RingX, RingRadius, UE_TWO_PI * (i + 1) / 12.0), 0.011);
	}

	// The rock face starts at the drill tips (model x 1.25 m), so everything stays just in front of it
	// and starts wide enough to be seen around the drill heads.
	constexpr double FaceX = 1.232;
	// Keeps the lowest points above the ground.
	auto AboveGround = [](FVector Point)
		{
			Point.Z = FMath::Max(Point.Z, 0.06);
			return Point;
		};

	// Three streams through the gaps between the drill heads.
	for (int32 Stream = 0; Stream < 3; ++Stream)
	{
		const double Gap = UE_PI / 6.0 + UE_TWO_PI * Stream / 3.0;

		// Particles: loose on the rock face, faster towards the ring.
		for (int32 i = 0; i < 18; ++i)
		{
			const double Phase = FMath::Frac(IntakeTime * 0.9 + i / 18.0 + Stream * 0.11);
			const double Pull = Phase * Phase;
			const double Angle = Gap + (1.0 - Pull) * 1.0 * FMath::Sin(i * 7.3 + Stream);
			const double StartRadius = 0.52 + 0.14 * FMath::Sin(i * 3.1 + Stream * 2.0);
			const FVector Point = Around(FMath::Lerp(FaceX, RingX, Pull), FMath::Lerp(StartRadius, RingRadius, Pull), Angle);
			const double Size = FMath::Lerp(0.05, 0.025, Pull);
			Pieces.Emplace(FQuat(FVector(1.0, 1.0, 1.0).GetSafeNormal(), IntakeTime * 6.0 + i), ToMesh(AboveGround(Point)), FVector(Size));
		}

		// Two jagged discharges from the ring to the rock, changing 18 times per second.
		FRandomStream Random(FMath::FloorToInt32(IntakeTime * 18.0) * 31 + Stream * 977 + int32(GetUniqueID()));
		for (int32 Arc = 0; Arc < 2; ++Arc)
		{
			const bool bSpark = Random.FRand() < 0.8f;
			const double EndRadius = Random.FRandRange(0.42f, 0.62f);
			const double EndAngle = Gap + Random.FRandRange(-0.9f, 0.9f);
			FVector Previous = Around(RingX, RingRadius, Gap);
			for (int32 i = 1; i <= 5; ++i)
			{
				const double T = i / 5.0;
				FVector Next = Around(FMath::Lerp(RingX, FaceX, T), FMath::Lerp(RingRadius, EndRadius, T), FMath::Lerp(Gap, EndAngle, T));
				if (i < 5)
				{
					Next += FVector(Random.FRandRange(-0.012f, 0.012f), Random.FRandRange(-0.05f, 0.05f), Random.FRandRange(-0.05f, 0.05f));
				}
				Next = AboveGround(Next);
				AddBar(Previous, Next, bSpark ? 0.016 : 0.0);
				Previous = Next;
			}
		}
	}

	if (Intake->GetInstanceCount() != Pieces.Num())
	{
		Intake->ClearInstances();
		Intake->AddInstances(Pieces, false);
		UE_LOG(LogOSRMSVoxel, Display, TEXT("Digger: intake effect active (%d pieces)."), Pieces.Num());
	}
	else
	{
		Intake->BatchUpdateInstancesTransforms(0, Pieces, false, true, true);
	}
	Intake->SetVisibility(true);
}

void AOSRMSDigger::UpdateAnimation(float TimeScale, float DeltaSeconds)
{
	if (!WalkAnimation || !DrillAnimation)
	{
		return;
	}

	const bool bDigging = State == EOSRMSDiggerState::Digging;
	// Not while standing on another Digger: the front legs would hang in the air.
	const float LowerTarget = (bDigging && bLowDig && Lift < 0.05 && HasLowDigAnimations()) ? LowerSeconds : 0.0f;
	LowerTime = FMath::FInterpConstantTo(LowerTime, LowerTarget, DeltaSeconds * FMath::Min(TimeScale, 4.0f), 1.0f);
	const bool bDown = LowerTime >= LowerSeconds;
	const bool bBending = LowerTime > 0.0f && !bDown;

	// While on another Digger the bend follows that body, otherwise the terrain ahead.
	const float BendTarget = float(Lift >= 0.05 ? PassBend : GroundBend);
	ShownBend = FMath::FInterpConstantTo(ShownBend, BendTarget, DeltaSeconds * FMath::Min(TimeScale, 4.0f), BendPerSecond);

	UAnimationAsset* Wanted = WalkAnimation.Get();
	if (bBending)
	{
		Wanted = LowerAnimation.Get();
	}
	else if (bDown)
	{
		Wanted = LowDrillAnimation.Get();
	}
	else if (bDigging)
	{
		Wanted = DrillAnimation.Get();
	}
	else if (WalkBlend && IsWalking())
	{
		Wanted = WalkBlend.Get();
	}

	const UAnimSingleNodeInstance* Node = Mesh->GetSingleNodeInstance();
	if (!Node || Node->GetAnimationAsset() != Wanted)
	{
		Mesh->SetAnimation(Wanted);
		Mesh->Stop();
		Mesh->SetPosition(0.0f, false);
	}
	if (WalkBlend && Wanted == WalkBlend.Get())
	{
		if (UAnimSingleNodeInstance* Single = Mesh->GetSingleNodeInstance())
		{
			Single->SetBlendSpacePosition(FVector(ShownBend, 0.0, 0.0));
		}
	}

	if (bBending)
	{
		// Shown frame by frame, so the same animation also serves for coming up again.
		if (Mesh->IsPlaying())
		{
			Mesh->Stop();
		}
		Mesh->SetPosition(LowerTime, false);
	}
	else if (bDown || bDigging || IsWalking())
	{
		// The loops follow the time scale. The drills are capped lower, so their teeth do not appear to stand still.
		const bool bDrilling = bDown || bDigging;
		const float Direction = DockPhase == EOSRMSDockPhase::Backing ? -1.0f : 1.0f;
		Mesh->SetPlayRate(Direction * FMath::Min(TimeScale, bDrilling ? 2.0f : 4.0f));
		if (!Mesh->IsPlaying())
		{
			Mesh->Play(true);
		}
	}
	else if (Mesh->IsPlaying())
	{
		Mesh->Stop();
		Mesh->SetPosition(0.0f, false);
	}
}

void AOSRMSDigger::UpdateGroundFit(double Seconds)
{
	const FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
	const FVector Location = GetActorLocation();
	const FQuat Rotation = GetActorQuat();
	const int32 Version = World.GetEditVersion();

	// Only measure again after moving, turning or a change of the terrain.
	if (Version != FitEditVersion || !Location.Equals(FitLocation, 5.0) || Rotation.AngularDistance(FitRotation) > 0.03)
	{
		FitLocation = Location;
		FitRotation = Rotation;
		FitEditVersion = Version;
		if (Version != GFieldVersion || GRawField.Num() > 100000)
		{
			ClearGroundCache();
			GFieldVersion = Version;
		}
		WantedFit = FVector(-ClawSinkMeters, 0.0, 0.0);
		GroundBend = 0.0;

		bool bNear = true;
		if (const UWorld* GameWorld = GetWorld())
		{
			if (GameWorld->ViewLocationsRenderedLastFrame.Num() > 0)
			{
				bNear = false;
				for (const FVector& View : GameWorld->ViewLocationsRenderedLastFrame)
				{
					bNear |= FVector::DistSquared(View, Location) < FMath::Square(GroundFitViewDistanceMeters * 100.0);
				}
			}
		}

		// Not while the body still turns onto the surface or while walking over another Digger.
		const bool bFlat = FVector::DotProduct(Rotation.GetUpVector(), SurfaceNormal) > 0.985 && Lift < 0.05;
		if (bNear && bFlat)
		{
			// Positions of the outer claws in the model: front left, front right, rear left, rear right.
			constexpr double FrontX = 0.55;
			constexpr double RearX = -0.75;
			constexpr double SideY = 0.39;
			const FVector2D Claws[4] = { { FrontX, -SideY }, { FrontX, SideY }, { RearX, -SideY }, { RearX, SideY } };
			const FVector Centre = (Location - OSRMSAsteroidCentreWorldCm()) / 100.0;
			const FVector Down = -Rotation.GetUpVector();
			double Ground[4] = {};
			bool bFound[4] = {};

			// Ground height compared with the flat feet of the model, searched from 0.6 m above to 0.7 m below them.
			enum class EGround : uint8 { Found, Wall, Nothing };
			auto Measure = [&](double X, double Y, double& Out)
				{
					const FVector Top = Centre + Rotation.RotateVector(FVector(X, Y, 0.1));
					if (IsInVisibleRock(World, Top))
					{
						return EGround::Wall;
					}
					for (double Depth = 0.1; Depth <= 1.3; Depth += 0.1)
					{
						if (!IsInVisibleRock(World, Top + Down * Depth))
						{
							continue;
						}
						double Near = Depth - 0.1;
						double Far = Depth;
						for (int32 k = 0; k < 3; ++k)
						{
							const double Mid = (Near + Far) * 0.5;
							(IsInVisibleRock(World, Top + Down * Mid) ? Far : Near) = Mid;
						}
						Out = FMath::Clamp(0.6 - (Near + Far) * 0.5, -0.35, 0.35);
						return EGround::Found;
					}
					return EGround::Nothing;
				};

			for (int32 i = 0; i < 4; ++i)
			{
				bFound[i] = Measure(Claws[i].X, Claws[i].Y, Ground[i]) == EGround::Found;
			}

			// Bend the front half up or down when the ground just ahead is higher or lower.
			auto HeightAt = [&](double X)
				{
					double Height = 0.0;
					const EGround Result = Measure(X, 0.0, Height);
					return Result == EGround::Wall ? 0.6 : (Result == EGround::Nothing ? -0.7 : Height);
				};
			const double Step = HeightAt(1.35) - HeightAt(0.4);
			GroundBend = FMath::Sign(Step) * FMath::Clamp((FMath::Abs(Step) - 0.12) / 0.35, 0.0, 1.0);

			auto Average = [&](int32 A, int32 B, double& Out)
				{
					const int32 Count = int32(bFound[A]) + int32(bFound[B]);
					if (Count > 0)
					{
						Out = ((bFound[A] ? Ground[A] : 0.0) + (bFound[B] ? Ground[B] : 0.0)) / double(Count);
					}
					return Count > 0;
				};

			double Front = 0.0;
			double Rear = 0.0;
			double Left = 0.0;
			double Right = 0.0;
			const bool bFront = Average(0, 1, Front);
			const bool bRear = Average(2, 3, Rear);
			const bool bLeft = Average(0, 2, Left);
			const bool bRight = Average(1, 3, Right);

			double Height = bFront ? Front : Rear;
			double Pitch = 0.0;
			double Roll = 0.0;
			if (bFront && bRear)
			{
				const double Slope = (Front - Rear) / (FrontX - RearX);
				Height = Rear - Slope * RearX;
				Pitch = FMath::RadiansToDegrees(FMath::Atan(Slope));
			}
			if (bLeft && bRight)
			{
				Roll = FMath::RadiansToDegrees(FMath::Atan((Left - Right) / (2.0 * SideY)));
			}
			WantedFit = FVector(FMath::Clamp(Height - ClawSinkMeters, -0.45, 0.25),
				FMath::Clamp(Pitch, -20.0, 20.0), FMath::Clamp(Roll, -20.0, 20.0));
		}
	}

	ShownFit = FMath::VInterpTo(ShownFit, WantedFit, float(Seconds), 10.0f);
	// The actor is 0.5 m above the surface; the origin of the model is at its feet.
	Mesh->SetRelativeLocationAndRotation(FVector(0.0, 0.0, -50.0 + ShownFit.X * 100.0), FRotator(ShownFit.Y + PassPitch, 0.0, ShownFit.Z));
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
			// Without a suitable place the Digger uses the cell next to the block and points its nose at it.
			FVector Spot;
			if (FindDigSpot(Stand, Spot))
			{
				StandMeters = Spot;
			}
			State = EOSRMSDiggerState::MovingToTarget;
		}
		// Do not leave with a half load when the next blocks are only waiting for the layer above.
		else if (GetLoadTotal() > 0 && !Mgr->IsWaitingForUpperBlocks())
		{
			State = EOSRMSDiggerState::MovingToDropoff;
		}
		break;
	}
	case EOSRMSDiggerState::MovingToTarget:
	{
		// First come up from the previous block.
		if (LowerTime <= 0.0f && MoveTowards(StandMeters, Dt))
		{
			DigProgress = 0.0;
			const FVector Centre(double(Target.X) + 0.5, double(Target.Y) + 0.5, double(Target.Z) + 0.5);
			bLowDig = FVector::DotProduct(Centre - PositionMeters, SurfaceNormal) < -LowDigOffsetMeters;
			State = EOSRMSDiggerState::Digging;
		}
		break;
	}
	case EOSRMSDiggerState::Digging:
	{
		DigProgress += Dt;
		AimAtTarget(Dt);
		if (DigProgress >= DigSecondsPerBlock)
		{
			FinishDig(Mgr);
		}
		break;
	}
	case EOSRMSDiggerState::MovingToDropoff:
	{
		UpdateDropoff(Mgr, Dt);
		break;
	}
	}

	UpdateAnimation(Mgr->GetTimeScale(), DeltaSeconds);
	UpdateGroundFit(double(DeltaSeconds) * FMath::Max(1.0, double(Mgr->GetTimeScale())));
	UpdateIntake(double(DeltaSeconds) * FMath::Min(2.0, double(Mgr->GetTimeScale())));
}