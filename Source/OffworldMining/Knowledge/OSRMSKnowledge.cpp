#include "OSRMSKnowledge.h"

namespace
{
	int32 PopCount32(uint32 V)
	{
		V = V - ((V >> 1) & 0x55555555u);
		V = (V & 0x33333333u) + ((V >> 2) & 0x33333333u);
		return int32((((V + (V >> 4)) & 0x0F0F0F0Fu) * 0x01010101u) >> 24);
	}

	int32 BitIndex(const FOSRMSBlockCoord& Coord)
	{
		using namespace OSRMSVoxelConstants;
		return (Coord.X & ChunkMask) | ((Coord.Y & ChunkMask) << ChunkShift) | ((Coord.Z & ChunkMask) << (2 * ChunkShift));
	}
}

bool FOSRMSKnowledge::IsKnown(const FOSRMSBlockCoord& Coord) const
{
	const TArray<uint32>* Bits = Chunks.Find(FOSRMSChunkCoord::FromBlock(Coord));
	if (!Bits || Bits->Num() == 0)
	{
		return false;
	}
	const int32 Index = BitIndex(Coord);
	return ((*Bits)[Index >> 5] & (1u << (Index & 31))) != 0;
}

bool FOSRMSKnowledge::TryGetComposition(const FOSRMSVoxelWorld& World, const FOSRMSBlockCoord& Coord, FOSRMSBlockComposition& OutComposition) const
{
	if (!IsKnown(Coord) || World.GetBlockState(Coord) != EOSRMSBlockState::Solid)
	{
		return false;
	}
	OutComposition = World.GetComposition(Coord);
	return true;
}

int64 FOSRMSKnowledge::ScanSphere(const FOSRMSVoxelWorld& World, const FOSRMSBlockCoord& Centre, double RadiusMeters)
{
	using namespace OSRMSVoxelConstants;

	const double Radius = FMath::Max(RadiusMeters, 0.0);
	const int32 Reach = FMath::CeilToInt(Radius);
	const int64 R2 = int64(Radius * Radius);
	const int32 C[3] = { Centre.X, Centre.Y, Centre.Z };

	const FOSRMSChunkCoord MinChunk = FOSRMSChunkCoord::FromBlock(FOSRMSBlockCoord(Centre.X - Reach, Centre.Y - Reach, Centre.Z - Reach));
	const FOSRMSChunkCoord MaxChunk = FOSRMSChunkCoord::FromBlock(FOSRMSBlockCoord(Centre.X + Reach, Centre.Y + Reach, Centre.Z + Reach));

	int64 NewlyKnown = 0;
	for (int32 Cz = MinChunk.Z; Cz <= MaxChunk.Z; ++Cz)
	{
		for (int32 Cy = MinChunk.Y; Cy <= MaxChunk.Y; ++Cy)
		{
			for (int32 Cx = MinChunk.X; Cx <= MaxChunk.X; ++Cx)
			{
				const FOSRMSChunkCoord Chunk(Cx, Cy, Cz);
				const FOSRMSBlockCoord Min = Chunk.MinBlock();
				const int32 Lo[3] = { Min.X, Min.Y, Min.Z };

				int64 Near2 = 0;
				int64 Far2 = 0;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					const int64 DLo = int64(C[Axis]) - Lo[Axis];
					const int64 DHi = int64(Lo[Axis]) + ChunkSize - 1 - C[Axis];
					int64 Nearest = 0;
					if (DLo < 0) { Nearest = -DLo; }
					else if (DHi < 0) { Nearest = -DHi; }
					const int64 Farthest = FMath::Max(FMath::Abs(DLo), FMath::Abs(DHi));
					Near2 += Nearest * Nearest;
					Far2 += Farthest * Farthest;
				}
				if (Near2 > R2)
				{
					continue;
				}

				const EOSRMSChunkClass ChunkClass = World.ClassifyChunk(Chunk);
				if (ChunkClass == EOSRMSChunkClass::Empty)
				{
					continue;
				}

				const bool bCreated = !Chunks.Contains(Chunk);
				int64 ChunkNew = 0;
				{
					TArray<uint32>& Bits = Chunks.FindOrAdd(Chunk);
					if (Bits.Num() == 0)
					{
						Bits.SetNumZeroed(WordsPerChunk);
					}

					if (ChunkClass == EOSRMSChunkClass::Solid && Far2 <= R2)
					{
						int32 Already = 0;
						for (const uint32 W : Bits) { Already += PopCount32(W); }
						for (uint32& W : Bits) { W = 0xFFFFFFFFu; }
						ChunkNew = BlocksPerChunk - Already;
					}
					else
					{
						for (int32 Lz = 0; Lz < ChunkSize; ++Lz)
						{
							const int64 Dz = int64(Min.Z + Lz) - Centre.Z;
							if (Dz * Dz > R2) { continue; }
							for (int32 Ly = 0; Ly < ChunkSize; ++Ly)
							{
								const int64 Dy = int64(Min.Y + Ly) - Centre.Y;
								if (Dz * Dz + Dy * Dy > R2) { continue; }
								for (int32 Lx = 0; Lx < ChunkSize; ++Lx)
								{
									const int64 Dx = int64(Min.X + Lx) - Centre.X;
									if (Dz * Dz + Dy * Dy + Dx * Dx > R2) { continue; }
									if (ChunkClass == EOSRMSChunkClass::Mixed
										&& World.GetBlockState(FOSRMSBlockCoord(Min.X + Lx, Min.Y + Ly, Min.Z + Lz)) != EOSRMSBlockState::Solid)
									{
										continue;
									}
									const int32 Index = Lx | (Ly << ChunkShift) | (Lz << (2 * ChunkShift));
									uint32& Word = Bits[Index >> 5];
									const uint32 Mask = 1u << (Index & 31);
									if (!(Word & Mask))
									{
										Word |= Mask;
										++ChunkNew;
									}
								}
							}
						}
					}
				}

				if (bCreated && ChunkNew == 0)
				{
					Chunks.Remove(Chunk);
				}
				KnownCount += ChunkNew;
				NewlyKnown += ChunkNew;
			}
		}
	}
	return NewlyKnown;
}

void FOSRMSKnowledge::Clear()
{
	Chunks.Empty();
	KnownCount = 0;
}

SIZE_T FOSRMSKnowledge::GetMemoryBytes() const
{
	SIZE_T Total = Chunks.GetAllocatedSize();
	for (const TPair<FOSRMSChunkCoord, TArray<uint32>>& Pair : Chunks)
	{
		Total += Pair.Value.GetAllocatedSize();
	}
	return Total;
}

int64 FOSRMSKnowledge::RecountKnown() const
{
	int64 Count = 0;
	for (const TPair<FOSRMSChunkCoord, TArray<uint32>>& Pair : Chunks)
	{
		for (const uint32 W : Pair.Value) { Count += PopCount32(W); }
	}
	return Count;
}

FOSRMSKnowledge& OSRMSGetKnowledge()
{
	static FOSRMSKnowledge Instance;
	return Instance;
}