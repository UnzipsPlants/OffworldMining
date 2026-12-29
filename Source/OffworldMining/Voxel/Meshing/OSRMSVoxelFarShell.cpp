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
	// Rocks in the distance. M_FarShell hides them close to the camera, where the real rocks are loaded.
	constexpr double RockRange = 800.0;      // meters from the start point
	constexpr double SmallRockRange = 300.0; // beyond this only rocks of 2 m and larger
	TArray<FVector4> Rocks;
	World.GetRocksNearTop(RockRange, Rocks);

	// Height of the far surface in meters at a direction, so the rocks rest on what is drawn.
	auto ShellRadius = [&](const FVector& Dir)
		{
			const double Theta = FMath::Acos(FMath::Clamp(Dir.Z, -1.0, 1.0));
			const double LatPos = FMath::Pow(Theta / UE_DOUBLE_PI, 1.0 / 1.6) * LatCount;
			double Phi = FMath::Atan2(Dir.Y, Dir.X);
			if (Phi < 0.0)
			{
				Phi += 2.0 * UE_DOUBLE_PI;
			}
			const double LonPos = Phi / (2.0 * UE_DOUBLE_PI) * LonCount;
			const int32 Lat = FMath::Clamp(FMath::FloorToInt32(LatPos), 0, LatCount - 1);
			const int32 Lon = FMath::Clamp(FMath::FloorToInt32(LonPos), 0, LonCount - 1);
			const double Tv = LatPos - Lat;
			const double Tu = LonPos - Lon;
			auto At = [&](int32 La, int32 Lo) { return Vertices[La * (LonCount + 1) + Lo].Size() / 100.0; };
			return FMath::Lerp(FMath::Lerp(At(Lat, Lon), At(Lat, Lon + 1), Tu), FMath::Lerp(At(Lat + 1, Lon), At(Lat + 1, Lon + 1), Tu), Tv);
		};

	// Corners and faces of an icosahedron.
	const double G = 1.618033988749895;
	const FVector Ico[12] =
	{
		FVector(-1, G, 0), FVector(1, G, 0), FVector(-1, -G, 0), FVector(1, -G, 0),
		FVector(0, -1, G), FVector(0, 1, G), FVector(0, -1, -G), FVector(0, 1, -G),
		FVector(G, 0, -1), FVector(G, 0, 1), FVector(-G, 0, -1), FVector(-G, 0, 1)
	};
	static const int32 IcoFaces[20][3] =
	{
		{0,11,5}, {0,5,1}, {0,1,7}, {0,7,10}, {0,10,11}, {1,5,9}, {5,11,4}, {11,10,2}, {10,7,6}, {7,1,8},
		{3,9,4}, {3,4,2}, {3,2,6}, {3,6,8}, {3,8,9}, {4,9,5}, {2,4,11}, {6,2,10}, {8,6,7}, {9,8,1}
	};

	TArray<FVector> RockVertices;
	TArray<FVector> RockNormals;
	TArray<FVector2D> RockUV;
	TArray<FLinearColor> RockColors;
	TArray<int32> RockTriangles;
	int32 RockCount = 0;
	for (const FVector4& Rock : Rocks)
	{
		const FVector Position(Rock.X, Rock.Y, Rock.Z);
		const FVector Up = Position.GetSafeNormal();
		const double Radius = Rock.W;
		if (Radius < 1.0 && FVector2D(Position.X, Position.Y).Size() > SmallRockRange)
		{
			continue;
		}
		++RockCount;
		const FVector Centre = Up * ((ShellRadius(Up) + 0.4 + 0.3 * Radius) * 100.0);
		FRandomStream Random(FMath::RoundToInt32(Position.X * 7.0 + Position.Y * 131.0));
		FVector Side;
		FVector Other;
		Up.FindBestAxisVectors(Side, Other);
		FVector Corners[12];
		for (int32 i = 0; i < 12; ++i)
		{
			const FVector D = Ico[i].GetSafeNormal();
			const double Reach = Radius * 100.0 * (0.8 + 0.35 * Random.FRand());
			Corners[i] = Centre + (Side * D.X + Other * D.Y + Up * (D.Z * 0.75)) * Reach;
		}
		FLinearColor Colour = FLinearColor(0.231f, 0.202f, 0.187f, 1.0f) * (0.92f + 0.16f * Random.FRand()) * World.GetCraterShade(Up);
		Colour.A = 1.0f;
		for (const int32(&Face)[3] : IcoFaces)
		{
			const FVector P0 = Corners[Face[0]];
			FVector P1 = Corners[Face[1]];
			FVector P2 = Corners[Face[2]];
			const FVector Outward = (P0 + P1 + P2) / 3.0 - Centre;
			if (FVector::DotProduct(FVector::CrossProduct(P1 - P0, P2 - P0), Outward) > 0.0)
			{
				Swap(P1, P2);
			}
			const FVector Normal = -FVector::CrossProduct(P1 - P0, P2 - P0).GetSafeNormal();
			const int32 First = RockVertices.Num();
			RockVertices.Append({ P0, P1, P2 });
			for (int32 i = 0; i < 3; ++i)
			{
				RockTriangles.Add(First + i);
				RockNormals.Add(Normal);
				RockUV.Add(FVector2D::ZeroVector);
				RockColors.Add(Colour);
			}
		}
	}
	if (RockVertices.Num() > 0)
	{
		Mesh->CreateMeshSection_LinearColor(1, RockVertices, RockTriangles, RockNormals, RockUV, RockColors, TArray<FProcMeshTangent>(), false);
		if (UMaterialInterface* Material = GetShellMaterial())
		{
			Mesh->SetMaterial(1, Material);
		}
	}

	UE_LOG(LogOSRMSVoxel, Log, TEXT("Far view built: %d segments, %d faces, %d rocks."), Segments, LonCount * LatCount, RockCount);
}