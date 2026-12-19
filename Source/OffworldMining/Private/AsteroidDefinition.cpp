#include "AsteroidDefinition.h"

FRandomStream UAsteroidDefinition::MakeChunkStream(int32 ChunkX, int32 ChunkY, int32 ChunkZ, int32 Salt) const
{
	uint32 Hash = GetTypeHash(Seed);
	Hash = HashCombine(Hash, GetTypeHash(ChunkX));
	Hash = HashCombine(Hash, GetTypeHash(ChunkY));
	Hash = HashCombine(Hash, GetTypeHash(ChunkZ));
	Hash = HashCombine(Hash, GetTypeHash(Salt));
	return FRandomStream(static_cast<int32>(Hash));
}

FRandomStream UAsteroidDefinition::MakeGlobalStream(int32 Salt) const
{
	const uint32 Hash = HashCombine(GetTypeHash(Seed), GetTypeHash(Salt));
	return FRandomStream(static_cast<int32>(Hash));
}