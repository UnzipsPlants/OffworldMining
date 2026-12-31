#include "OSRMSStartZone.h"

#include "OSRMSDigger.h"
#include "OSRMSDigManager.h"
#include "OSRMSRobotPlaceholder.h"
#include "OSRMSSurfacePath.h"
#include "OSRMSVoxelFarShell.h"
#include "OSRMSVoxelStreamer.h"
#include "OSRMSVoxelWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Math/RotationMatrix.h"

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSStartZone, Log, All);

namespace
{
	// Point on the asteroid surface (meters from the centre) in the given direction.
	FVector SurfacePointOf(const FOSRMSVoxelWorld& Voxel, const FVector& Direction)
	{
		const FVector Dir = Direction.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		return Dir * Voxel.GetSurfaceRadius(Dir);
	}

	// Outward surface normal, estimated from the surface points around the given direction.
	FVector SurfaceNormalAt(const FOSRMSVoxelWorld& Voxel, const FVector& Direction)
	{
		const FVector Dir = Direction.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		const FVector Origin = SurfacePointOf(Voxel, Dir);
		const FVector Helper = (FMath::Abs(Dir.Z) < 0.9) ? FVector(0.0, 0.0, 1.0) : FVector(1.0, 0.0, 0.0);
		const FVector T1 = FVector::CrossProduct(Helper, Dir).GetSafeNormal();
		const FVector T2 = FVector::CrossProduct(Dir, T1);
		const double Step = 2.0;

		const FVector A = SurfacePointOf(Voxel, Origin + T1 * Step) - SurfacePointOf(Voxel, Origin - T1 * Step);
		const FVector B = SurfacePointOf(Voxel, Origin + T2 * Step) - SurfacePointOf(Voxel, Origin - T2 * Step);
		FVector Normal = FVector::CrossProduct(A, B).GetSafeNormal();
		if (Normal.IsNearlyZero())
		{
			return Dir;
		}
		if (FVector::DotProduct(Normal, Dir) < 0.0)
		{
			Normal = -Normal;
		}
		return Normal;
	}

	FVector MetersToWorldCm(const FVector& Meters)
	{
		return OSRMSAsteroidCentreWorldCm() + Meters * 100.0;
	}

	AOSRMSDigManager* StartZoneFindOrSpawnManager(UWorld* World)
	{
		for (TActorIterator<AOSRMSDigManager> It(World); It; ++It)
		{
			return *It;
		}
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		return World->SpawnActor<AOSRMSDigManager>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	}

	void EnsureStreamer(UWorld* World)
	{
		for (TActorIterator<AOSRMSVoxelStreamer> It(World); It; ++It)
		{
			return;
		}
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		if (AOSRMSVoxelStreamer* Streamer = World->SpawnActor<AOSRMSVoxelStreamer>(FVector::ZeroVector, FRotator::ZeroRotator, Params))
		{
			Streamer->Configure(4, 2);
		}
	}

	// Low detail view of the whole asteroid, so the horizon is filled beyond the loaded chunks.
	void EnsureFarShell(UWorld* World, const FOSRMSVoxelWorld& Voxel)
	{
		for (TActorIterator<AOSRMSVoxelFarShell> It(World); It; ++It)
		{
			return;
		}
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		if (AOSRMSVoxelFarShell* Shell = World->SpawnActor<AOSRMSVoxelFarShell>(OSRMSAsteroidCentreWorldCm(), FRotator::ZeroRotator, Params))
		{
			Shell->Build(Voxel, 360);
		}
	}
}

AOSRMSStartZone::AOSRMSStartZone()
{
	PrimaryActorTick.bCanEverTick = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

bool AOSRMSStartZone::Place()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	Clear();

	FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();

	// Surface point and orientation of the start zone.
	const FVector Dir = StartDirection.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	const FVector Origin = SurfacePointOf(Voxel, Dir);
	const FVector Up = SurfaceNormalAt(Voxel, Dir);

	FVector Forward = HeadingDirection - Up * FVector::DotProduct(HeadingDirection, Up);
	if (Forward.IsNearlyZero())
	{
		Forward = FVector::CrossProduct(Up, FVector(0.0, 1.0, 0.0));
	}
	Forward = Forward.GetSafeNormal();

	const FRotator Rotation = FRotationMatrix::MakeFromXZ(Forward, Up).Rotator();
	const FRotationMatrix Frame(Rotation);
	HiveForward = Frame.GetUnitAxis(EAxis::X);
	HiveRight = Frame.GetUnitAxis(EAxis::Y);
	HiveUp = Frame.GetUnitAxis(EAxis::Z);

	// Height of the surface under the HIVE footprint: the HIVE stands on the average height.
	double HeightSum = 0.0;
	double MinHeight = 1.0e30;
	double MaxHeight = -1.0e30;
	int32 SampleCount = 0;
	for (int32 Ix = -1; Ix <= 1; ++Ix)
	{
		for (int32 Iy = -1; Iy <= 1; ++Iy)
		{
			const FVector Q = Origin + HiveForward * (double(Ix) * HiveLengthMeters * 0.5) + HiveRight * (double(Iy) * HiveWidthMeters * 0.5);
			const FVector S = SurfacePointOf(Voxel, Q);
			const double H = FVector::DotProduct(S - Origin, HiveUp);
			HeightSum += H;
			MinHeight = FMath::Min(MinHeight, H);
			MaxHeight = FMath::Max(MaxHeight, H);
			++SampleCount;
		}
	}
	SurfaceSpreadMeters = MaxHeight - MinHeight;
	const FVector BaseCentre = Origin + HiveUp * (HeightSum / double(SampleCount));
	HiveCentreMeters = BaseCentre + HiveUp * (HiveHeightMeters * 0.5);

	if (SurfaceSpreadMeters > 0.5)
	{
		UE_LOG(LogOSRMSStartZone, Warning, TEXT("The surface under the HIVE varies by %.2f m; the HIVE may float or sink slightly."), SurfaceSpreadMeters);
	}

	// Protected zone: footprint plus margin, from the HIVE top down to the protected depth.
	FOSRMSProtectedBox Box;
	Box.AxisX = HiveForward;
	Box.AxisY = HiveRight;
	Box.AxisZ = HiveUp;
	Box.HalfExtents = FVector(
		HiveLengthMeters * 0.5 + ProtectMarginMeters,
		HiveWidthMeters * 0.5 + ProtectMarginMeters,
		(HiveHeightMeters + ProtectDepthMeters) * 0.5);
	Box.Centre = BaseCentre + HiveUp * ((HiveHeightMeters - ProtectDepthMeters) * 0.5);
	Voxel.ClearProtectedBoxes();
	Voxel.AddProtectedBox(Box);

	// Ground position of a robot: on the surface below the given point, half a meter up (robots are 1 m high).
	auto GroundPoint = [&Voxel](const FVector& Q)
		{
			const FVector D = Q.GetSafeNormal();
			return SurfacePointOf(Voxel, D) + D * 0.5;
		};

	const double RobotForward = HiveLengthMeters * 0.5 + RobotDistanceMeters;
	const FVector DiggerStart = GroundPoint(BaseCentre + HiveForward * RobotForward - HiveRight * RobotSideOffsetMeters);
	const FVector BuilderStart = GroundPoint(BaseCentre + HiveForward * RobotForward + HiveRight * RobotSideOffsetMeters);
	DropoffMeters = GroundPoint(BaseCentre + HiveForward * (HiveLengthMeters * 0.5 + DropoffDistanceMeters));

	// Robot routes go around the HIVE and the standing Builder.
	OSRMSSurfacePath::ClearBlockedBoxes();
	FOSRMSProtectedBox HiveBlock;
	HiveBlock.AxisX = HiveForward;
	HiveBlock.AxisY = HiveRight;
	HiveBlock.AxisZ = HiveUp;
	// Extends 1 m below the base, so no route leads under the HIVE where the ground is uneven.
	HiveBlock.Centre = HiveCentreMeters - HiveUp * 0.5;
	HiveBlock.HalfExtents = FVector(HiveLengthMeters * 0.5, HiveWidthMeters * 0.5, HiveHeightMeters * 0.5 + 0.5);
	OSRMSSurfacePath::AddBlockedBox(HiveBlock);
	FOSRMSProtectedBox BuilderBlock = HiveBlock;
	BuilderBlock.Centre = BuilderStart;
	BuilderBlock.HalfExtents = BuilderScale * 0.5;
	OSRMSSurfacePath::AddBlockedBox(BuilderBlock);

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// HIVE placeholder: a box of the HIVE size (the placeholder cube is 1 x 1 x 1 m at scale 1).
	if (AOSRMSRobotPlaceholder* Hive = World->SpawnActor<AOSRMSRobotPlaceholder>(
		AOSRMSRobotPlaceholder::StaticClass(),
		FTransform(Rotation, MetersToWorldCm(HiveCentreMeters), FVector(HiveLengthMeters, HiveWidthMeters, HiveHeightMeters)),
		Params))
	{
		Hive->RobotRole = TEXT("HIVE");
		Spawned.Add(Hive);
	}

	// Builder placeholder (no behaviour yet).
	if (AOSRMSRobotPlaceholder* Builder = World->SpawnActor<AOSRMSRobotPlaceholder>(
		AOSRMSRobotPlaceholder::StaticClass(),
		FTransform(Rotation, MetersToWorldCm(BuilderStart), BuilderScale),
		Params))
	{
		Builder->RobotRole = TEXT("Builder");
		Spawned.Add(Builder);
	}

	// The real Digger, delivering to the front of the HIVE.
	AOSRMSDigManager* Manager = StartZoneFindOrSpawnManager(World);
	AOSRMSDigger* Digger = World->SpawnActor<AOSRMSDigger>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (Manager && Digger)
	{
		Manager->SetDropoffMeters(DropoffMeters);
		// The rear connector of the Digger (1.25 m behind its centre) touches the front of the HIVE.
		Manager->SetDock(GroundPoint(BaseCentre + HiveForward * (HiveLengthMeters * 0.5 + 1.27)), HiveForward);
		Digger->Init(Manager, DiggerStart);
		Spawned.Add(Digger);
	}
	else
	{
		UE_LOG(LogOSRMSStartZone, Warning, TEXT("The Digger or the dig manager could not be created."));
	}

	EnsureStreamer(World);
	EnsureFarShell(World, Voxel);

	bPlaced = true;
	LogStatus();
	return true;
}

void AOSRMSStartZone::Clear()
{
	for (TWeakObjectPtr<AActor>& Actor : Spawned)
	{
		if (AActor* Alive = Actor.Get())
		{
			Alive->Destroy();
		}
	}
	Spawned.Reset();
	OSRMSGetDebugVoxelWorld().ClearProtectedBoxes();
	OSRMSSurfacePath::ClearBlockedBoxes();
	bPlaced = false;
}

void AOSRMSStartZone::LogStatus() const
{
	if (!bPlaced)
	{
		UE_LOG(LogOSRMSStartZone, Log, TEXT("The start zone is not placed."));
		return;
	}
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	UE_LOG(LogOSRMSStartZone, Log, TEXT("Start zone: HIVE centre (%.1f, %.1f, %.1f) m, up (%.3f, %.3f, %.3f), surface variation %.2f m, protected boxes %d"),
		HiveCentreMeters.X, HiveCentreMeters.Y, HiveCentreMeters.Z, HiveUp.X, HiveUp.Y, HiveUp.Z, SurfaceSpreadMeters, Voxel.GetProtectedBoxCount());
	UE_LOG(LogOSRMSStartZone, Log, TEXT("Drop-off point (%.1f, %.1f, %.1f) m, %d actors placed"),
		DropoffMeters.X, DropoffMeters.Y, DropoffMeters.Z, Spawned.Num());
}

void AOSRMSStartZone::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Clear();
	Super::EndPlay(EndPlayReason);
}