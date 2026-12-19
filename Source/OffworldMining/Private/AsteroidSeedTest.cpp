#include "AsteroidSeedTest.h"
#include "AsteroidDefinition.h"

AAsteroidSeedTest::AAsteroidSeedTest()
{
	PrimaryActorTick.bCanEverTick = false;
}

void AAsteroidSeedTest::BeginPlay()
{
	Super::BeginPlay();

	if (!Definition)
	{
		UE_LOG(LogTemp, Warning, TEXT("[AsteroidSeedTest] No Definition assigned."));
		return;
	}

	FRandomStream A = Definition->MakeChunkStream(TestChunk.X, TestChunk.Y, TestChunk.Z);
	FRandomStream B = Definition->MakeChunkStream(TestChunk.X, TestChunk.Y, TestChunk.Z);
	FRandomStream C = Definition->MakeChunkStream(TestChunk.X + 1, TestChunk.Y, TestChunk.Z);

	const float A1 = A.FRand();
	const float A2 = A.FRand();
	const float B1 = B.FRand();
	const float B2 = B.FRand();
	const float C1 = C.FRand();

	UE_LOG(LogTemp, Warning, TEXT("[AsteroidSeedTest] %s seed %d chunk (%d,%d,%d): %f %f"),
		*Definition->AsteroidName.ToString(), Definition->Seed,
		TestChunk.X, TestChunk.Y, TestChunk.Z, A1, A2);

	const bool bSameChunkRepeats = FMath::IsNearlyEqual(A1, B1) && FMath::IsNearlyEqual(A2, B2);
	const bool bOtherChunkDiffers = !FMath::IsNearlyEqual(A1, C1);

	UE_LOG(LogTemp, Warning, TEXT("[AsteroidSeedTest] Same chunk repeats: %s. Neighbour chunk differs: %s."),
		bSameChunkRepeats ? TEXT("YES") : TEXT("NO"),
		bOtherChunkDiffers ? TEXT("YES") : TEXT("NO"));
}