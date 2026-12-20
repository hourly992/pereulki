#include "PereulkiCharacter.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

namespace
{
    constexpr float WalkSpeed = 400.0f;
    constexpr float RunSpeed = 620.0f;
    constexpr double EyeHeight = 72.0;
    constexpr float ShovelFovDeg = 74.0f; // Естественный взгляд глазами на лопату без «рыбьего глаза»
    float DefaultStreetFovDeg()
    {
        return 2.0f * FMath::RadiansToDegrees(FMath::Atan(
            FMath::Tan(FMath::DegreesToRadians(32.0f)) * (16.0f / 9.0f)));
    }
}

APereulkiCharacter::APereulkiCharacter()
{
    PrimaryActorTick.bCanEverTick = true;
    bUseControllerRotationYaw = true;
    GetCapsuleComponent()->InitCapsuleSize(30, 90);

    UCharacterMovementComponent* Movement = GetCharacterMovement();
    Movement->MaxWalkSpeed = WalkSpeed;
    Movement->MaxStepHeight = 30;
    Movement->SetWalkableFloorAngle(45);
    Movement->GravityScale = 2000.0f / 980.0f;
    Movement->bOrientRotationToMovement = false;

    View = CreateDefaultSubobject<UCameraComponent>(TEXT("StreetView"));
    View->SetupAttachment(GetCapsuleComponent());
    View->SetRelativeLocation(FVector(0, 0, EyeHeight));
    View->SetFieldOfView(DefaultStreetFovDeg());
    View->bUsePawnControlRotation = true;
}

void APereulkiCharacter::Walk(const FVector2D& Direction, const bool bRun)
{
    const FVector2D Input = Direction.GetClampedToMaxSize(1);
    LastForwardInput = Input.X;
    bMotionRequested = !Input.IsNearlyZero();
    const bool bCanRun = bRun && SnowSpeedScale > 0.92f;
    bRunRequested = bCanRun;
    GetCharacterMovement()->MaxWalkSpeed = (bCanRun ? RunSpeed : WalkSpeed) * SnowSpeedScale;
    AddMovementInput(GetActorForwardVector(), Input.X);
    AddMovementInput(GetActorRightVector(), Input.Y);
}

void APereulkiCharacter::SetSnowPushState(const float InSpeedScale, const float InEffort, const float InEffortPhase,
    const bool bInShovelMode)
{
    SnowSpeedScale = FMath::Clamp(InSpeedScale, 0.16f, 1.0f);
    SnowEffort = FMath::Clamp(InEffort, 0.0f, 1.0f);
    SnowEffortPhase = InEffortPhase;
    bShovelModeActive = bInShovelMode;
    if (GetCharacterMovement()->MovementMode == MOVE_None)
    {
        SnowCameraBlend = bInShovelMode ? 1.0f : 0.0f;
        if (View)
        {
            View->SetFieldOfView(FMath::Lerp(DefaultStreetFovDeg(), ShovelFovDeg, SnowCameraBlend));
        }
    }
    const bool bCanRun = bRunRequested && SnowSpeedScale > 0.92f;
    GetCharacterMovement()->MaxWalkSpeed = (bCanRun ? RunSpeed : WalkSpeed) * SnowSpeedScale;
}

float APereulkiCharacter::GetActiveCameraFov() const
{
    return View ? View->FieldOfView : DefaultStreetFovDeg();
}

void APereulkiCharacter::ApplySnowWalkStepPreview(const float StepDistanceCm, const float InSpeedScale,
    const float InEffort, const float InEffortPhase, const bool bResetPhase)
{
    bShovelModeActive = true;
    SnowCameraBlend = 1.0f;
    SnowSpeedScale = FMath::Clamp(InSpeedScale, 0.16f, 1.0f);
    SnowEffort = FMath::Clamp(InEffort, 0.0f, 1.0f);
    SnowEffortPhase = InEffortPhase;
    if (bResetPhase)
    {
        BobPhase = 0.0f;
    }
    BobEnvelope = 1.0f;
    RunEnvelope = 0.0f;

    // При упоре лопаты в снег шаг короче (~38 см вместо ~68 см) и покачивание тяжелее!
    const float HeavyW = FMath::Clamp(FMath::Max(SnowEffort, (1.0f - SnowSpeedScale) * 1.15f), 0.0f, 1.0f);
    const float StrideCycleCm = FMath::Lerp(136.0f, 76.0f, HeavyW); // 2 шага (левый + правый) на полный цикл
    BobPhase = FMath::Fmod(BobPhase + (StepDistanceCm / StrideCycleCm) * 2.0f * UE_PI, 4.0f * UE_PI);

    const float VertAmp = FMath::Lerp(1.85f, 2.95f, HeavyW);
    const float LatAmp = FMath::Lerp(1.15f, 1.95f, HeavyW);
    const float RollAmp = FMath::Lerp(0.42f, 1.05f, HeavyW);
    const float PitchAmp = FMath::Lerp(0.28f, 0.72f, HeavyW);

    // Вертикальная волна шага (2 пика на цикл левый/правый) + мягкий акцент тяжести при переносе веса.
    const float StepWave = -FMath::Cos(BobPhase * 2.0f);
    const float HeavyPlant = -0.28f * HeavyW * FMath::Pow(FMath::Max(0.0f, FMath::Cos(BobPhase * 2.0f)), 2.0f);
    const float LatWave = FMath::Sin(BobPhase);

    const float EffortY = (0.28f * FMath::Sin(SnowEffortPhase * 1.8f + 1.1f)) * SnowEffort;
    const float EffortZ = (0.40f * FMath::Sin(SnowEffortPhase) + 0.20f * FMath::Sin(SnowEffortPhase * 2.5f)) * SnowEffort;

    CurrentBobY = LatWave * LatAmp + EffortY;
    CurrentBobZ = (StepWave * VertAmp) + (HeavyPlant * 1.6f) + EffortZ;
    CurrentBobRoll = LatWave * RollAmp;
    CurrentBobPitch = (StepWave * PitchAmp) - (0.35f * HeavyW);

    if (View)
    {
        View->SetFieldOfView(FMath::Lerp(DefaultStreetFovDeg(), ShovelFovDeg, SnowCameraBlend));
        View->SetRelativeLocation(FVector(0.0, CurrentBobY, EyeHeight + CurrentBobZ));
    }
}

void APereulkiCharacter::ResetViewMotion()
{
    PreviousPosition = GetActorLocation();
    BobPhase = BobEnvelope = RunEnvelope = 0;
    SnowCameraBlend = 0.0f;
    CurrentBobY = CurrentBobZ = CurrentBobRoll = CurrentBobPitch = 0.0f;
    LastForwardInput = 0;
    SnowSpeedScale = 1.0f;
    SnowEffort = 0.0f;
    SnowEffortPhase = 0.0f;
    GetCharacterMovement()->MaxWalkSpeed = WalkSpeed;
    bMotionRequested = bRunRequested = bShovelModeActive = false;
    View->SetFieldOfView(DefaultStreetFovDeg());
    View->SetRelativeLocation(FVector(0, 0, EyeHeight));
    View->SetRelativeRotation(FRotator::ZeroRotator);
}

void APereulkiCharacter::CalcCamera(const float DeltaTime, FMinimalViewInfo& OutResult)
{
    Super::CalcCamera(DeltaTime, OutResult);

    // Плавное покачивание головы в такт шагам (при упоре лопаты в снег шаг короче и тяжелее).
    OutResult.Rotation.Pitch += CurrentBobPitch;
    OutResult.Rotation.Roll += CurrentBobRoll;

    if (SnowEffort > 0.001f)
    {
        // Короткая силовая пульсация от упора лопаты в снег (без раскачки «морской болезни»).
        const float E = SnowEffort;
        const float Ph = SnowEffortPhase;
        const float PitchPulse = (-0.32f + 0.36f * FMath::Sin(Ph * 0.65f) + 0.16f * FMath::Sin(Ph * 2.1f)) * E;
        const float RollShudder = (0.28f * FMath::Sin(Ph * 1.45f) + 0.14f * FMath::Cos(Ph * 2.9f)) * E;
        OutResult.Rotation.Pitch += PitchPulse;
        OutResult.Rotation.Roll += RollShudder;
    }
}

void APereulkiCharacter::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);

    // Плавный переход FOV к естественному человеческому взгляду (74° без рыбьего глаза) только у дорожки дома №5.
    SnowCameraBlend = FMath::FInterpTo(SnowCameraBlend, bShovelModeActive ? 1.0f : 0.0f, DeltaSeconds, 5.5f);
    if (View)
    {
        View->SetFieldOfView(FMath::Lerp(DefaultStreetFovDeg(), ShovelFovDeg, SnowCameraBlend));
    }

    if (GetCharacterMovement()->MovementMode == MOVE_None)
    {
        // В режиме VisualQA положение шага задаётся явно через ApplySnowWalkStepPreview — не затираем его.
        return;
    }

    const FVector Position = GetActorLocation();
    const float Distance = FVector::Dist2D(Position, PreviousPosition);
    PreviousPosition = Position;
    const bool bMoving = bMotionRequested && GetCharacterMovement()->IsMovingOnGround() && Distance > 0.01f;
    BobEnvelope = FMath::FInterpConstantTo(BobEnvelope, bMoving ? 1.0f : 0.0f, DeltaSeconds, 6.5f);
    RunEnvelope = FMath::FInterpConstantTo(RunEnvelope, bMoving && bRunRequested ? 1.0f : 0.0f, DeltaSeconds, 5.0f);

    const float HeavyW = FMath::Clamp(FMath::Max(SnowEffort, (1.0f - SnowSpeedScale) * 1.15f), 0.0f, 1.0f);
    if (bMoving)
    {
        // Обычная ходьба: ~68 см/шаг (136 см полный цикл левый+правый). При упоре лопаты в снег шаг короче (~38 см -> 76 см цикл)!
        const float NormalStrideCycle = FMath::Lerp(136.0f, 168.0f, RunEnvelope);
        const float StrideCycleCm = FMath::Lerp(NormalStrideCycle, 76.0f, HeavyW);
        BobPhase = FMath::Fmod(BobPhase + (Distance / StrideCycleCm) * 2.0f * UE_PI, 4.0f * UE_PI);
    }

    const float Amount = BobEnvelope * FMath::Lerp(1.0f, 1.25f, RunEnvelope);
    const float VertAmp = FMath::Lerp(1.85f, 2.95f, HeavyW);
    const float LatAmp = FMath::Lerp(1.15f, 1.95f, HeavyW);
    const float RollAmp = FMath::Lerp(0.42f, 1.05f, HeavyW);
    const float PitchAmp = FMath::Lerp(0.28f, 0.72f, HeavyW);

    const float StepWave = -FMath::Cos(BobPhase * 2.0f);
    const float HeavyPlant = -0.28f * HeavyW * FMath::Pow(FMath::Max(0.0f, FMath::Cos(BobPhase * 2.0f)), 2.0f);
    const float LatWave = FMath::Sin(BobPhase);

    const float EffortY = (0.28f * FMath::Sin(SnowEffortPhase * 1.8f + 1.1f)) * SnowEffort;
    const float EffortZ = (0.40f * FMath::Sin(SnowEffortPhase) + 0.20f * FMath::Sin(SnowEffortPhase * 2.5f)) * SnowEffort;

    CurrentBobY = (LatWave * LatAmp) * Amount + EffortY;
    CurrentBobZ = ((StepWave * VertAmp) + (HeavyPlant * 1.6f)) * Amount + EffortZ;
    CurrentBobRoll = (LatWave * RollAmp) * Amount;
    CurrentBobPitch = ((StepWave * PitchAmp) - (0.35f * HeavyW)) * Amount;

    View->SetRelativeLocation(FVector(0.0, CurrentBobY, EyeHeight + CurrentBobZ));
}
