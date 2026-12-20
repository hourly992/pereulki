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
    const bool bCanRun = bRun && SnowSpeedScale > 0.92f;
    bRunRequested = bCanRun;
    GetCharacterMovement()->MaxWalkSpeed = (bCanRun ? RunSpeed : WalkSpeed) * SnowSpeedScale;
    AddMovementInput(GetActorForwardVector(), Input.X);
    AddMovementInput(GetActorRightVector(), Input.Y);
}

void APereulkiCharacter::SetSnowPushState(const float InSpeedScale, const bool bInShovelMode)
{
    SnowSpeedScale = FMath::Clamp(InSpeedScale, 0.16f, 1.0f);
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

void APereulkiCharacter::ResetViewMotion()
{
    SnowCameraBlend = 0.0f;
    LastForwardInput = 0;
    SnowSpeedScale = 1.0f;
    GetCharacterMovement()->MaxWalkSpeed = WalkSpeed;
    bRunRequested = bShovelModeActive = false;
    View->SetFieldOfView(DefaultStreetFovDeg());
    View->SetRelativeLocation(FVector(0, 0, EyeHeight));
    View->SetRelativeRotation(FRotator::ZeroRotator);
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
}
