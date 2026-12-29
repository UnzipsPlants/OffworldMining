#include "OSRMSVoxelMesher.h"

namespace
{
	constexpr float Iso = 0.5f;
	// How heavily the block itself counts relative to its neighbours. Higher gives sharper holes.
	constexpr float SelfWeight = 0.85f;

	const int32 GEdges[12][2] =
	{
		{ 0, 1 },{ 2, 3 },{ 4, 5 },{ 6, 7 },
		{ 0, 2 },{ 1, 3 },{ 4, 6 },{ 5, 7 },
		{ 0, 4 },{ 1, 5 },{ 2, 6 },{ 3, 7 }
	};

	FLinearColor CompositionToColor(const FOSRMSBlockComposition& C, const FOSRMSBlockCoord& Coord)
	{
		const FLinearColor RockColor(0.16f, 0.15f, 0.14f, 1.0f);
		const FLinearColor SilicateColor(0.30f, 0.27f, 0.23f, 1.0f);
		const FLinearColor IronColor(0.45f, 0.20f, 0.10f, 1.0f);
		const FLinearColor CarbonColor(0.02f, 0.02f, 0.025f, 1.0f);
		const FLinearColor CopperColor(0.10f, 0.40f, 0.32f, 1.0f);
		const FLinearColor NickelColor(0.72f, 0.08f, 0.04f, 1.0f);
		const FLinearColor TitaniumColor(0.60f, 0.62f, 0.66f, 1.0f);
		const FLinearColor HydratedColor(0.04f, 0.30f, 0.85f, 1.0f);
		const FLinearColor UraniumColor(0.45f, 0.75f, 0.12f, 1.0f);

		const float Inv = 0.01f;
		FLinearColor Result = RockColor * (float(C.Rock) * Inv)
			+ SilicateColor * (float(C.SilicateRock) * Inv)
			+ IronColor * (float(C.IronOre) * Inv)
			+ CarbonColor * (float(C.Carbon) * Inv)
			+ CopperColor * (float(C.CopperOre) * Inv)
			+ NickelColor * (float(C.NickelMaterial) * Inv)
			+ TitaniumColor * (float(C.TitaniumMinerals) * Inv)
			+ HydratedColor * (float(C.HydratedMinerals) * Inv)
			+ UraniumColor * (float(C.Uranium) * Inv);

		const uint32 H = HashCombine(HashCombine(::GetTypeHash(Coord.X), ::GetTypeHash(Coord.Y)), ::GetTypeHash(Coord.Z));
		const float Variation = 0.85f + 0.30f * (float(H & 0xFFFF) / 65535.0f);
		Result = Result * Variation;
		Result.A = 1.0f;
		return Result;
	}
}

FOSRMSMeshData OSRMSVoxelMesher::BuildSurface(const FOSRMSVoxelWorld& World, const FOSRMSBlockCoord& Min, const FIntVector& Size)
{
	FOSRMSMeshData Data;
	const int32 Nx = Size.X;
	const int32 Ny = Size.Y;
	const int32 Nz = Size.Z;
	if (Nx <= 0 || Ny <= 0 || Nz <= 0)
	{
		return Data;
	}

	// Step 1: raw field values for all blocks in the area plus a border of 2 blocks.
	const int32 Ox = Nx + 4;
	const int32 Oy = Ny + 4;
	const int32 Oz = Nz + 4;
	TArray<float> F0;
	F0.SetNumUninitialized(Ox * Oy * Oz);
	for (int32 Z = 0; Z < Oz; ++Z)
	{
		for (int32 Y = 0; Y < Oy; ++Y)
		{
			for (int32 X = 0; X < Ox; ++X)
			{
				F0[(Z * Oy + Y) * Ox + X] = float(World.GetSurfaceField(FOSRMSBlockCoord(Min.X + X - 2, Min.Y + Y - 2, Min.Z + Z - 2)));
			}
		}
	}

	// Step 2: light blending with the 26 neighbouring blocks (rounds the corners of dug areas).
	const int32 Sx = Nx + 2;
	const int32 Sy = Ny + 2;
	const int32 Sz = Nz + 2;
	TArray<float> Field;
	Field.SetNumUninitialized(Sx * Sy * Sz);
	for (int32 Z = 0; Z < Sz; ++Z)
	{
		for (int32 Y = 0; Y < Sy; ++Y)
		{
			for (int32 X = 0; X < Sx; ++X)
			{
				const int32 Cx = X + 1;
				const int32 Cy = Y + 1;
				const int32 Cz = Z + 1;
				float Sum = 0.0f;
				for (int32 Dz = -1; Dz <= 1; ++Dz)
				{
					for (int32 Dy = -1; Dy <= 1; ++Dy)
					{
						for (int32 Dx = -1; Dx <= 1; ++Dx)
						{
							if (Dx != 0 || Dy != 0 || Dz != 0)
							{
								Sum += F0[((Cz + Dz) * Oy + (Cy + Dy)) * Ox + (Cx + Dx)];
							}
						}
					}
				}
				const float Centre = F0[(Cz * Oy + Cy) * Ox + Cx];
				Field[(Z * Sy + Y) * Sx + X] = SelfWeight * Centre + (1.0f - SelfWeight) * (Sum / 26.0f);
			}
		}
	}

	auto SampleIndex = [&](int32 X, int32 Y, int32 Z) { return (Z * Sy + Y) * Sx + X; };

	TArray<FLinearColor> SampleColor;
	TArray<uint8> SampleColorReady;
	SampleColor.SetNumUninitialized(Sx * Sy * Sz);
	SampleColorReady.SetNumZeroed(Sx * Sy * Sz);

	auto GetColor = [&](int32 X, int32 Y, int32 Z) -> FLinearColor
		{
			const int32 I = SampleIndex(X, Y, Z);
			if (!SampleColorReady[I])
			{
				const FOSRMSBlockCoord B(Min.X + X - 1, Min.Y + Y - 1, Min.Z + Z - 1);
				SampleColor[I] = CompositionToColor(World.GetComposition(B), B)
					* World.GetCraterShade(FVector(B.X + 0.5, B.Y + 0.5, B.Z + 0.5));
				SampleColorReady[I] = 1;
			}
			return SampleColor[I];
		};

	// Step 3: at most one vertex per cell (between 8 block centres), created when needed.
	TArray<int32> CellVertex;
	CellVertex.Init(-1, (Nx + 1) * (Ny + 1) * (Nz + 1));

	auto GetVertex = [&](int32 Ci, int32 Cj, int32 Ck) -> int32
		{
			const int32 CellIdx = (Ck * (Ny + 1) + Cj) * (Nx + 1) + Ci;
			if (CellVertex[CellIdx] >= 0)
			{
				return CellVertex[CellIdx];
			}

			float V[8];
			for (int32 i = 0; i < 8; ++i)
			{
				V[i] = Field[SampleIndex(Ci + (i & 1), Cj + ((i >> 1) & 1), Ck + ((i >> 2) & 1))];
			}

			FVector Sum = FVector::ZeroVector;
			int32 Count = 0;
			for (int32 e = 0; e < 12; ++e)
			{
				const int32 A = GEdges[e][0];
				const int32 B = GEdges[e][1];
				const bool bInA = V[A] >= Iso;
				const bool bInB = V[B] >= Iso;
				if (bInA == bInB)
				{
					continue;
				}
				const double T = double((Iso - V[A]) / (V[B] - V[A]));
				const FVector Pa(double(Ci + (A & 1)) - 0.5, double(Cj + ((A >> 1) & 1)) - 0.5, double(Ck + ((A >> 2) & 1)) - 0.5);
				const FVector Pb(double(Ci + (B & 1)) - 0.5, double(Cj + ((B >> 1) & 1)) - 0.5, double(Ck + ((B >> 2) & 1)) - 0.5);
				Sum += Pa + (Pb - Pa) * T;
				++Count;
			}
			const FVector Pos = (Count > 0) ? Sum / double(Count) : FVector(double(Ci), double(Cj), double(Ck));

			// The normal points towards lower field values, which is outward from the rock.
			const FVector Gradient(
				double((V[1] + V[3] + V[5] + V[7]) - (V[0] + V[2] + V[4] + V[6])),
				double((V[2] + V[3] + V[6] + V[7]) - (V[0] + V[1] + V[4] + V[5])),
				double((V[4] + V[5] + V[6] + V[7]) - (V[0] + V[1] + V[2] + V[3])));
			const FVector Normal = (-Gradient).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);

			// Colour: average of the solid corner blocks, so veins blend softly over the surface.
			FLinearColor Colour(0.0f, 0.0f, 0.0f, 0.0f);
			int32 SolidCorners = 0;
			for (int32 i = 0; i < 8; ++i)
			{
				if (V[i] >= Iso)
				{
					Colour += GetColor(Ci + (i & 1), Cj + ((i >> 1) & 1), Ck + ((i >> 2) & 1));
					++SolidCorners;
				}
			}
			Colour = (SolidCorners > 0) ? Colour * (1.0f / float(SolidCorners)) : FLinearColor(0.16f, 0.15f, 0.14f, 1.0f);
			Colour.A = 1.0f;

			const int32 Index = Data.Vertices.Num();
			Data.Vertices.Add(Pos * 100.0);
			Data.Normals.Add(Normal);
			Data.UV0.Add(FVector2D(0.0, 0.0));
			Data.Colors.Add(Colour);
			CellVertex[CellIdx] = Index;
			return Index;
		};

	auto EmitQuad = [&](int32 C0[3], int32 C1[3], int32 C2[3], int32 C3[3])
		{
			const int32 I0 = GetVertex(C0[0], C0[1], C0[2]);
			const int32 I1 = GetVertex(C1[0], C1[1], C1[2]);
			const int32 I2 = GetVertex(C2[0], C2[1], C2[2]);
			const int32 I3 = GetVertex(C3[0], C3[1], C3[2]);

			// Choose the winding so that the front of the triangles faces outward.
			const FVector Cross = FVector::CrossProduct(Data.Vertices[I1] - Data.Vertices[I0], Data.Vertices[I2] - Data.Vertices[I0]);
			const FVector Outward = Data.Normals[I0] + Data.Normals[I1] + Data.Normals[I2] + Data.Normals[I3];
			if (FVector::DotProduct(Cross, Outward) > 0.0)
			{
				Data.Triangles.Append({ I0, I2, I1, I0, I3, I2 });
			}
			else
			{
				Data.Triangles.Append({ I0, I1, I2, I0, I2, I3 });
			}
			++Data.FaceCount;
		};

	// Step 4: for every edge with a sign change, create a face through the four surrounding cells.
	for (int32 Z = 1; Z <= Nz; ++Z)
	{
		for (int32 Y = 1; Y <= Ny; ++Y)
		{
			for (int32 X = 1; X <= Nx; ++X)
			{
				const bool bHere = Field[SampleIndex(X, Y, Z)] >= Iso;

				if (bHere != (Field[SampleIndex(X + 1, Y, Z)] >= Iso))
				{
					int32 A[3] = { X, Y - 1, Z - 1 };
					int32 B[3] = { X, Y, Z - 1 };
					int32 C[3] = { X, Y, Z };
					int32 D[3] = { X, Y - 1, Z };
					EmitQuad(A, B, C, D);
				}
				if (bHere != (Field[SampleIndex(X, Y + 1, Z)] >= Iso))
				{
					int32 A[3] = { X - 1, Y, Z - 1 };
					int32 B[3] = { X, Y, Z - 1 };
					int32 C[3] = { X, Y, Z };
					int32 D[3] = { X - 1, Y, Z };
					EmitQuad(A, B, C, D);
				}
				if (bHere != (Field[SampleIndex(X, Y, Z + 1)] >= Iso))
				{
					int32 A[3] = { X - 1, Y - 1, Z };
					int32 B[3] = { X, Y - 1, Z };
					int32 C[3] = { X, Y, Z };
					int32 D[3] = { X - 1, Y, Z };
					EmitQuad(A, B, C, D);
				}
			}
		}
	}

	return Data;
}