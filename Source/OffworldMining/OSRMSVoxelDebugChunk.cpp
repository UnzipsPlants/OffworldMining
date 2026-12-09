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
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Materiaal /Game/Starter-asteroid/Materials/M_VoxelVertexColor niet gevonden; het terrein blijft grijs."));
			}
		}
		return Cached.Get();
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

	if (UMaterialInterface* Material = GetVoxelMaterial())
	{
		Mesh->SetMaterial(0, Material);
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