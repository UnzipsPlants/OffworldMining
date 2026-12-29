#include "OSRMSVoxelFarShell.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	UMaterialInterface* GetShellMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached;
		static bool bWarned = false;
		if (!Cached.IsValid())
		{
			Cached = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Starter-asteroid/Materials/M_FarShell.M_FarShell"), nullptr, LOAD_NoWarn);
			if (!Cached.IsValid() && !bWarned)
			{
				bWarned = true;
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Material /Game/Starter-asteroid/Materials/M_FarShell not found; the shell uses the default material."));
			}
		}
		return Cached.Get();
	}
}

AOSRMSVoxelFarShell::AOSRMSVoxelFarShell()
{
	PrimaryActorTick.bCanEverTick = false;
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
	RootComponent = Mesh;
}

void AOSRMSVoxelFarShell::Build(const FOSRMSVoxelWorld& World, int32 Segments)
{
	const int32 LonCount = Segments;
	const int32 LatCount = Segments / 2;

	TArray<FVector> Vertices;
	TArray<FVector> Dirs;
	TArray<FVector> Normals;
	TArray<FVector2D> UV0;
	TArray<FLinearColor> Colors;
	TArray<int32> Triangles;

	const int32 VertexCount = (LonCount + 1) * (LatCount + 1);
	Vertices.Reserve(VertexCount);
	Dirs.Reserve(VertexCount);
	UV0.Reserve(VertexCount);
	Colors.Reserve(VertexCount);
	Triangles.Reserve(LonCount * LatCount * 6);

	for (int32 Lat = 0; Lat <= LatCount; ++Lat)
	{
		const double V = double(Lat) / double(LatCount);
		// More rings near the start point (V = 0), so the near craters keep their shape.
		const double Theta = UE_DOUBLE_PI * FMath::Pow(V, 1.6);
		for (int32 Lon = 0; Lon <= LonCount; ++Lon)
		{
			const double U = double(Lon) / double(LonCount);
			const double Phi = 2.0 * UE_DOUBLE_PI * U;
			const FVector Dir(FMath::Sin(Theta) * FMath::Cos(Phi), FMath::Sin(Theta) * FMath::Sin(Phi), FMath::Cos(Theta));

			// The shell lies 1 m below the surface. M_FarShell hides it close to the camera, where the chunks are loaded.
			const double SurfaceR = World.GetSurfaceRadius(Dir);
			Vertices.Add(Dir * ((SurfaceR - 1.0) * 100.0));
			Dirs.Add(Dir);
			UV0.Add(FVector2D(U, V));

			const uint32 H = HashCombine(::GetTypeHash(Lat), ::GetTypeHash(Lon % LonCount));
			const float Noise = float(H & 0xFFFF) / 65535.0f;
			// Average colour of the default block composition, matching the near terrain.
			FLinearColor Colour = FLinearColor(0.231f, 0.202f, 0.187f, 1.0f) * (0.97f + 0.06f * Noise) * World.GetCraterShade(Dir);
			Colour.A = 1.0f;
			Colors.Add(Colour);
		}
	}

	auto AddTriangle = [&](int32 A, int32 B, int32 C)
		{
			const FVector Cross = FVector::CrossProduct(Vertices[B] - Vertices[A], Vertices[C] - Vertices[A]);
			const FVector Outward = Dirs[A] + Dirs[B] + Dirs[C];
			if (FVector::DotProduct(Cross, Outward) > 0.0)
			{
				Triangles.Add(A); Triangles.Add(C); Triangles.Add(B);
			}
			else
			{
				Triangles.Add(A); Triangles.Add(B); Triangles.Add(C);
			}
		};

	for (int32 Lat = 0; Lat < LatCount; ++Lat)
	{
		for (int32 Lon = 0; Lon < LonCount; ++Lon)
		{
			const int32 I0 = Lat * (LonCount + 1) + Lon;
			const int32 I1 = I0 + 1;
			const int32 I2 = I0 + (LonCount + 1);
			const int32 I3 = I2 + 1;
			AddTriangle(I0, I2, I1);
			AddTriangle(I1, I2, I3);
		}
	}

	// Normals from the triangles, so the bumps are visible in the lighting.
	Normals.SetNumZeroed(Vertices.Num());
	for (int32 i = 0; i + 2 < Triangles.Num(); i += 3)
	{
		const int32 A = Triangles[i];
		const int32 B = Triangles[i + 1];
		const int32 C = Triangles[i + 2];
		const FVector Cross = FVector::CrossProduct(Vertices[B] - Vertices[A], Vertices[C] - Vertices[A]);
		Normals[A] -= Cross;
		Normals[B] -= Cross;
		Normals[C] -= Cross;
	}
	for (int32 i = 0; i < Normals.Num(); ++i)
	{
		Normals[i] = Normals[i].GetSafeNormal(UE_SMALL_NUMBER, Dirs[i]);
	}
	// Merge the normals along the seam and use the radial direction at the poles.
	for (int32 Lat = 0; Lat <= LatCount; ++Lat)
	{
		const int32 First = Lat * (LonCount + 1);
		const int32 Last = First + LonCount;
		const FVector Merged = (Normals[First] + Normals[Last]).GetSafeNormal(UE_SMALL_NUMBER, Dirs[First]);
		Normals[First] = Merged;
		Normals[Last] = Merged;
	}
	for (int32 Lon = 0; Lon <= LonCount; ++Lon)
	{
		Normals[Lon] = Dirs[Lon];
		Normals[LatCount * (LonCount + 1) + Lon] = Dirs[LatCount * (LonCount + 1) + Lon];
	}

	Mesh->ClearAllMeshSections();
	Mesh->CreateMeshSection_LinearColor(0, Vertices, Triangles, Normals, UV0, Colors, TArray<FProcMeshTangent>(), false);
	if (UMaterialInterface* Material = GetShellMaterial())
	{
		Mesh->SetMaterial(0, Material);
	}
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Far view built: %d segments, %d faces."), Segments, LonCount * LatCount);
}