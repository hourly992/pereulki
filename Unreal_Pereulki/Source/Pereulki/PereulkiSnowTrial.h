#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PereulkiSnowTrial.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UProceduralMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture2D;

UCLASS()
class APereulkiSnowTrial : public AActor
{
    GENERATED_BODY()

public:
    APereulkiSnowTrial();

    static FVector Approach();
    static bool IsNear(const FVector& Position);

    bool Initialize();
    bool SetStandingPose(APawn& Pawn, const FVector2D& Position) const;
    bool HasLooseSnow() const { return ClearableRemainingVolume > 6000.0; }
    float GetBladeFillRatio() const;
    bool IsBladeFull() const;
    bool IsLiftedWithSnow() const { return ManualLift >= 0.32f && BladeLoad >= 1500.0; }
    float GetMoveSpeedScale() const { return CurrentSpeedScale; }
    float GetPushEffort() const { return CurrentPushEffort; }
    float GetEffortPhase() const { return EffortPhase; }
    int32 GetActivePresetIndex() const { return ActivePresetIndex; }

    void Advance(float DeltaSeconds, const FVector& PawnLocation, const FVector& Eye,
        const FRotator& View, float ForwardInput, float MouseDeltaX, float MouseDeltaY,
        bool bPushHeld, bool bManualThrowClick);
    void HideTool();

#if !UE_BUILD_SHIPPING
    bool VerifyShovelBefore(const FVector& PawnLocation, const FRotator& View);
    bool VerifyHitboxPrecision(FVector& OutCameraPos, FRotator& OutCameraRot);
    bool VerifyEdgeCrumblingLive(FVector& OutCameraPos, FRotator& OutCameraRot);
    bool VerifyPresetShowcase(int32 PresetId, float FillFraction, float AnimProgress,
        FVector& OutCameraPos, FRotator& OutCameraRot);
    bool VerifyBladeFullNoAutoThrow(FVector& OutCameraPos, FRotator& OutCameraRot);
    bool VerifyLiftedFullScoop(FVector& OutCameraPos, FRotator& OutCameraRot);
    bool VerifyManualLiftThrowLeft(FVector& OutCameraPos, FRotator& OutCameraRot);
    bool VerifyWalkBobStep(int32 StepIndex, FVector& OutPawnPos, FRotator& OutViewRot,
        float& OutStepDistCm, float& OutSpeedScale, float& OutEffort, float& OutEffortPhase);
    bool VerifyGrowingLeftPile();
#endif

private:
    enum class EParticleState : uint8
    {
        Airborne,
        RestingOnStrip,
        RestingInPile
    };

    enum class ESnowPieceKind : uint8
    {
        Clump,
        Pebble,
        Crumb
    };

    struct FEdgeCollapseEvent
    {
        int32 CellIndex = 0;
        FVector2D WallWorldXY = FVector2D::ZeroVector;
        FVector2D InwardDir2D = FVector2D::ZeroVector;
        FVector2D ForwardDir2D = FVector2D::ZeroVector;
        float TotalDrop = 0.f;
        float RemainingDrop = 0.f;
        float Age = 0.f;
        float Duration = 0.32f;
        float SpawnAccumVol = 0.f;
    };

    struct FSnowParticle
    {
        FVector Position = FVector::ZeroVector;
        FVector Velocity = FVector::ZeroVector;
        FRotator Rotation = FRotator::ZeroRotator;
        FRotator AngularVel = FRotator::ZeroRotator;
        FVector Scale = FVector::OneVector;
        double Volume = 0.0;
        float Radius = 1.5f;
        float RestAge = 0.f;
        uint32 Seed = 1;
        ESnowPieceKind Kind = ESnowPieceKind::Pebble;
        EParticleState State = EParticleState::Airborne;
        bool bCanFracture = false;
    };

    struct FShovelPieceSlot
    {
        FVector RestPos = FVector::ZeroVector;
        FVector Scale = FVector::OneVector;
        FRotator RestRot = FRotator::ZeroRotator;
        uint32 Seed = 1;
        ESnowPieceKind Kind = ESnowPieceKind::Pebble;
        float AppearT = 0.f;
        float SlideStartX = 1.5f;
        float SlideStartY = 0.f;
        float HopHeight = 1.0f;
        FRotator RollAmount = FRotator::ZeroRotator;
        float BreakAtT = -1.f;          // >= 0: крупный комок трескается при анимации набора
        int32 FractureParentIdx = -1;   // >= 0: осколок/камешек, вылетающий из треснувшего комка
        FVector FractureOffset = FVector::ZeroVector;
    };

    struct FShovelPreset
    {
        int32 Id = 0;
        FString Name;
        int32 Tier = 0;                 // 0=Light, 1=Mid, 2=Heavy, 3=Full
        bool bHasBaseBed = false;
        float BedXMin = -28.f;
        float BedXMax = -2.f;
        float BedYMin = -15.f;
        float BedYMax = 15.f;
        float BedPeakHeight = 2.5f;
        float BedCenterBiasY = 0.f;
        float BedRoughness = 0.6f;
        uint32 BedSeed = 100;
        TArray<FShovelPieceSlot> Pieces;
    };

    UPROPERTY()
    TObjectPtr<UMaterialInterface> FreshSnowMaterial;

    UPROPERTY()
    TObjectPtr<UMaterialInstanceDynamic> WalkwaySnowMID;

    UPROPERTY()
    TObjectPtr<UMaterialInstanceDynamic> ChunkSnowMID;

    UPROPERTY()
    TObjectPtr<UMaterialInstanceDynamic> CrustSnowMID;

    UPROPERTY()
    TObjectPtr<UMaterialInterface> CrustMaterial;

    UPROPERTY()
    TObjectPtr<UStaticMesh> PlayerShovelMeshAsset;

    UPROPERTY()
    TArray<TObjectPtr<UTexture2D>> Snow004Textures;

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> CrustLayer;

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> SnowLayer;

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> ParticleLayer;

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> ShovelMesh;

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> BladeSnowMesh;

    UPROPERTY()
    TObjectPtr<UProceduralMeshComponent> Burst;

    TArray<float> FloorSamples;
    TArray<float> GroundHeights;
    TArray<float> CrustHeights;
    TArray<float> CrustFootprintIndent;
    TArray<float> InitialSnow;
    TArray<float> SnowHeight;
    TArray<float> MarginBlend;
    TArray<uint8> ClearableMask;

    TArray<FVector> Vertices;
    TArray<FVector> Normals;
    TArray<FVector2D> SnowUVs;
    TArray<FLinearColor> VertexColors;
    TArray<int32> SnowIndices;

    TArray<FVector> CrustVerts;
    TArray<FVector> CrustNormals;
    TArray<FVector2D> CrustUVs;
    TArray<FLinearColor> CrustColors;
    TArray<int32> CrustIndices;
    int32 CrustX0 = 0;
    int32 CrustX1 = 0;
    int32 CrustY0 = 0;
    int32 CrustY1 = 0;

    TArray<FShovelPreset> ShovelPresets;
    int32 ActivePresetIndex = -1;
    int32 LastBuiltPresetIndex = -1;
    float LastBuiltAnimProgress = -1.f;
    float LastBuiltFillScale = -1.f;
    float ScoopAnimProgress = 1.f;
    float SmoothFillRatio = 0.f;
    int32 ThrowVisualPreset = -1;
    float ThrowVisualFill = 0.f;
    int32 ScoopCycleIndex = 0;
    double ScoopLeftCutAccum = 0.0;
    double ScoopRightCutAccum = 0.0;
    float ScoopVigorAccum = 0.f;
    int32 ScoopSampleCount = 0;
    int32 LightTierChoice = -1;
    int32 MidTierChoice = -1;
    int32 HeavyTierChoice = -1;
    int32 FullTierChoice = -1;

    TArray<FSnowParticle> Particles;
    TArray<FEdgeCollapseEvent> ActiveEdgeCollapses;
    TArray<FVector> ParticleVerts;
    TArray<FVector> ParticleNormals;
    TArray<FVector2D> ParticleUVs;
    TArray<FLinearColor> ParticleColors;
    TArray<int32> ParticleIndices;

    FVector2D LastBladeTipXY = FVector2D::ZeroVector;
    FVector2D LastPawnXY = FVector2D::ZeroVector;
    FTransform CurrentShovelTransform = FTransform::Identity;
    FVector SmoothedTipPos = FVector::ZeroVector;
    FQuat SmoothedShovelQuat = FQuat::Identity;
    FVector BurstOrigin = FVector::ZeroVector;
    TArray<FVector> FlakePositions;
    TArray<FVector> FlakeVelocities;

    double InitialClearableVolume = 0.0;
    double ClearableRemainingVolume = 0.0;
    double InitialTotalVolume = 0.0;
    double BladeLoad = 0.0;
    double SideDepositedVolume[2] = { 0.0, 0.0 };
    double StripParticlesPickedUpVolume = 0.0;
    int32 ParticlesSpawnedTotal = 0;
    int32 ParticlesCompactedTotal = 0;
    int32 EdgeCrumbleSpawnedTotal = 0;
    int32 ManualThrowsTotal = 0;
    float FootstepAccum = 0.f;
    float MipPinTimer = 0.f;
    float LastYaw = 0.f;
    float ManualLift = 0.f;
    float LeftSwipeAccum = 0.f;
    float CurrentSpeedScale = 1.f;
    float CurrentPushEffort = 0.f;
    float EffortPhase = 0.f;
    float BladeEngageAlpha = 0.f;
    float PushBiteRecoil = 0.f;
    float ScoopJostlePhase = 0.f;
    float TossTimer = 1.f;
    float BurstAge = 1.f;
    int32 TossSide = -1;
    int32 FootstepParity = 0;
    uint32 ParticleRngCounter = 101;
    bool bWasCutting = false;
    bool bHasLastBladeTip = false;
    bool bHasLastYaw = false;
    bool bHasLastPawn = false;
    bool bHasSmoothedShovel = false;
    bool bLayerCreated = false;
    bool bCrustCreated = false;

    void KeepSnowTexturesSharp();
    bool FindFloor(const FVector2D& Site, FVector& Foot, FVector* Normal = nullptr) const;
    bool BuildLayers();
    float GroundAt(const FVector2D& Site) const;
    float SnowSurfaceZAt(const FVector2D& Site, FVector2D* OutSlope = nullptr) const;
    FTransform ComputeShovelTransform(const FVector& Eye, const FRotator& View,
        bool bPushingIntoSnow, bool bLoweringBlade) const;
    float MeasureSnowAtRealBladeLip(const FTransform& ShovelXform, float& OutMaxTopZ) const;
    double ClearRealBladeSweep(const FVector2D& FromTipXY, const FVector2D& ToTipXY,
        const FVector2D& BladeFwd2D, const FVector2D& BladeRight2D, float TipWorldZ, int32 Side);
    void SpawnEdgeCrumble(const FVector2D& WallWorldXY, const FVector2D& InwardDir2D,
        const FVector2D& ForwardDir2D, float WallTopZ, double CrumbleVol);
    void UpdateEdgeCollapses(float DeltaSeconds, bool& bOutGridDirty);
    void SpawnParticle(const FVector& Origin, const FVector& Velocity, double Volume,
        float VisualSizeCm, ESnowPieceKind Kind, bool bCanFracture,
        EParticleState InitialState = EParticleState::Airborne);
    void UpdateParticles(float DeltaSeconds, bool& bOutGridDirty);
    void CompactParticleToHeightfield(const FSnowParticle& P);
    void DepositLumpyMound(const FVector2D& CenterWorld, double Volume, double Radius, uint32 Seed, bool bAllowClearableEdge);
    void RelaxRepose(int32 MinX, int32 MaxX, int32 MinY, int32 MaxY, int32 Iterations);
    void TriggerManualLeftThrow(const FVector& Eye, const FRotator& View);
    void RecordRealFootstep(const FVector2D& PawnXY, const FVector2D& MoveDir);
    void UpdateCrustGeometry();
    void UpdateSnowGeometry();
    void RebuildParticleMesh();
    void MakePlayerShovel();
    void BuildAllTenShovelPresets();
    void UpdatePresetSelection(float FillRatio, float ForwardSpeedCmPerSec, double SweptVol);
    void ResetScoopPresetCycle();
    void UpdateBladeSnowMesh(bool bForceRebuild = false, bool bForceClear = false);
    void MakeBurst();
    void DrawBurst(const FRotator& View);
    double ComputeTotalGridVolume() const;
    double ComputeTotalParticleVolume() const;
    float MaxSideRise(int32 Side) const;
};
