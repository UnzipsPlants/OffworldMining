#include "OSRMSVoxelDebugChunk.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	UMaterialInterface* GetVoxelMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached;
		static bool bWarned = false;
		if (!Cached.IsValid())
		{
			Cached = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Starter-asteroid/Materials/M_VoxelVertexColor.M_VoxelVertexColor"), nullptr, LOAD_NoWarn);
			if (!Cached.IsValid() && !bWarned)
			{
				bWarned = true;
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Material /Game/Starter-asteroid/Materials/M_VoxelVertexColor not found; the terrain stays grey."));
			}
		}
		return Cached.Get();
	}

	// Gravel: small visual stones without collision that cannot be mined. They are placed on the
	// terrain mesh, only where the original ground is still present.
	constexpr double GravelPerSquareMeter = 0.7;
	constexpr double GravelMinRadius = 0.075;     // diameter 0.15 m
	constexpr double GravelMaxRadius = 0.4;       // diameter 0.8 m
	constexpr double GroundTolerance = 0.6;       // meters from the original surface

	// Corners and faces of an icosahedron, the base shape of one gravel stone.
	constexpr double Golden = 1.6180339887498949;
	const FVector StoneCorners[12] = {
		FVector(-1, Golden, 0), FVector(1, Golden, 0), FVector(-1, -Golden, 0), FVector(1, -Golden, 0),
		FVector(0, -1, Golden), FVector(0, 1, Golden), FVector(0, -1, -Golden), FVector(0, 1, -Golden),
		FVector(Golden, 0, -1), FVector(Golden, 0, 1), FVector(-Golden, 0, -1), FVector(-Golden, 0, 1) };
	const int32 StoneFaces[20][3] = {
		{ 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 },
		{ 1, 5, 9 }, { 5, 11, 4 }, { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 },
		{ 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 }, { 3, 8, 9 },
		{ 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 } };

	void BuildGravel(const FOSRMSVoxelWorld& World, const FOSRMSMeshData& Ground, const FOSRMSBlockCoord& Min, FOSRMSMeshData& Out)
	{
		const FVector Origin(double(Min.X), double(Min.Y), double(Min.Z));
		auto BlockRemoved = [&World](const FVector& P)
			{
				const FOSRMSBlockCoord Block(FMath::FloorToInt32(P.X), FMath::FloorToInt32(P.Y), FMath::FloorToInt32(P.Z));
				return World.GetBlockState(Block) == EOSRMSBlockState::Removed;
			};

		for (int32 t = 0; t + 2 < Ground.Triangles.Num(); t += 3)
		{
			const FVector A = Ground.Vertices[Ground.Triangles[t]];
			const FVector B = Ground.Vertices[Ground.Triangles[t + 1]];
			const FVector C = Ground.Vertices[Ground.Triangles[t + 2]];
			const double Area = FVector::CrossProduct(B - A, C - A).Size() * 0.5 / 10000.0;
			const FVector Middle = (A + B + C) / 300.0 + Origin;

			// The same triangle always gives the same stone, also after the chunk is rebuilt.
			const FIntVector Key(FMath::RoundToInt32(Middle.X * 20.0), FMath::RoundToInt32(Middle.Y * 20.0), FMath::RoundToInt32(Middle.Z * 20.0));
			FRandomStream Random(int32(HashCombine(HashCombine(::GetTypeHash(Key.X), ::GetTypeHash(Key.Y)), ::GetTypeHash(Key.Z))));
			if (Random.FRand() >= Area * GravelPerSquareMeter)
			{
				continue;
			}

			const FVector Up = Middle.GetSafeNormal();
			if (FMath::Abs(Middle.Size() - World.GetSurfaceRadius(Up)) > GroundTolerance
				|| BlockRemoved(Middle) || BlockRemoved(Middle - Up * 0.6))
			{
				continue;
			}

			const double SizeValue = Random.FRand();
			const double Radius = FMath::Lerp(GravelMinRadius, GravelMaxRadius, SizeValue * SizeValue * SizeValue) * 100.0;
			const double R1 = FMath::Sqrt(double(Random.FRand()));
			const double R2 = Random.FRand();
			const FVector Centre = A * (1.0 - R1) + B * (R1 * (1.0 - R2)) + C * (R1 * R2) + Up * (Radius * 0.15);

			FVector Side;
			FVector Other;
			Up.FindBestAxisVectors(Side, Other);
			const double Turn = Random.FRand() * 2.0 * UE_DOUBLE_PI;
			const FVector X = Side * FMath::Cos(Turn) + Other * FMath::Sin(Turn);
			const FVector Y = FVector::CrossProduct(Up, X);

			FLinearColor Colour = Ground.Colors[Ground.Triangles[t]] * (0.8f + 0.45f * Random.FRand());
			Colour.A = 1.0f;

			// An uneven, flattened icosahedron with smooth normals, so the stone has soft edges.
			const int32 First = Out.Vertices.Num();
			FVector Corners[12];
			for (int32 i = 0; i < 12; ++i)
			{
				const FVector Direction = StoneCorners[i].GetSafeNormal();
				const double Reach = Radius * (0.8 + 0.4 * Random.FRand());
				Corners[i] = Centre + (X * Direction.X + Y * Direction.Y + Up * (Direction.Z * 0.65)) * Reach;
				Out.Vertices.Add(Corners[i]);
				Out.Normals.Add((X * Direction.X + Y * Direction.Y + Up * (Direction.Z / 0.65)).GetSafeNormal());
				Out.UV0.Add(FVector2D::ZeroVector);
				Out.Colors.Add(Colour);
			}

			for (int32 Face = 0; Face < 20; ++Face)
			{
				const int32 I0 = StoneFaces[Face][0];
				int32 I1 = StoneFaces[Face][1];
				int32 I2 = StoneFaces[Face][2];
				const FVector Outward = (Corners[I0] + Corners[I1] + Corners[I2]) / 3.0 - Centre;
				if (FVector::DotProduct(FVector::CrossProduct(Corners[I1] - Corners[I0], Corners[I2] - Corners[I0]), Outward) > 0.0)
				{
					Swap(I1, I2);
				}
				Out.Triangles.Append({ First + I0, First + I1, First + I2 });
			}
		}
	}
}

AOSRMSVoxelDebugChunk::AOSRMSVoxelDebugChunk()
{
	PrimaryActorTick.bCanEverTick = false;
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
	RootComponent = Mesh;
}

void AOSRMSVoxelDebugChunk::BuildFromWorld(const FOSRMSVoxelWorld& World, const FOSRMSBlockCoord& InMin, const FIntVector& InSize)
{
	ApplyMesh(OSRMSVoxelMesher::BuildSurface(World, InMin, InSize), InMin, InSize);
}

void AOSRMSVoxelDebugChunk::ApplyMesh(const FOSRMSMeshData& Data, const FOSRMSBlockCoord& InMin, const FIntVector& InSize)
{
	MinCoord = InMin;
	SizeBlocks = InSize;
	FaceCount = Data.FaceCount;

	Mesh->ClearAllMeshSections();
	if (Data.Vertices.Num() == 0)
	{
		return;
	}
	Mesh->CreateMeshSection_LinearColor(0, Data.Vertices, Data.Triangles, Data.Normals, Data.UV0, Data.Colors, TArray<FProcMeshTangent>(), false);

	FOSRMSMeshData Gravel;
	BuildGravel(OSRMSGetDebugVoxelWorld(), Data, InMin, Gravel);
	if (Gravel.Vertices.Num() > 0)
	{
		Mesh->CreateMeshSection_LinearColor(1, Gravel.Vertices, Gravel.Triangles, Gravel.Normals, Gravel.UV0, Gravel.Colors, TArray<FProcMeshTangent>(), false);
	}

	if (UMaterialInterface* Material = GetVoxelMaterial())
	{
		Mesh->SetMaterial(0, Material);
		Mesh->SetMaterial(1, Material);
	}
}

void AOSRMSVoxelDebugChunk::Rebuild()
{
	BuildFromWorld(OSRMSGetDebugVoxelWorld(), MinCoord, SizeBlocks);
}

FVector AOSRMSVoxelDebugChunk::WorldCmToAsteroidMeters(const FVector& WorldCm) const
{
	const FVector LocalCm = GetActorTransform().InverseTransformPosition(WorldCm);
	return LocalCm / 100.0 + FVector(double(MinCoord.X), double(MinCoord.Y), double(MinCoord.Z));
}

bool AOSRMSVoxelDebugChunk::OverlapsBlocks(const FOSRMSBlockCoord& BoxMin, const FOSRMSBlockCoord& BoxMax) const
{
	return BoxMax.X >= MinCoord.X && BoxMin.X <= MinCoord.X + SizeBlocks.X - 1
		&& BoxMax.Y >= MinCoord.Y && BoxMin.Y <= MinCoord.Y + SizeBlocks.Y - 1
		&& BoxMax.Z >= MinCoord.Z && BoxMin.Z <= MinCoord.Z + SizeBlocks.Z - 1;
}