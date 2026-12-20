#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "PereulkiCharacter.generated.h"

class UCameraComponent;

UCLASS()
class PEREULKI_API APereulkiCharacter : public ACharacter
{
    GENERATED_BODY()

public:
    APereulkiCharacter();
    virtual void Tick(float DeltaSeconds) override;
    virtual void CalcCamera(float DeltaTime, struct FMinimalViewInfo& OutResult) override;
    void Walk(const FVector2D& Direction, bool bRun);
    void SetSnowPushState(float InSpeedScale, float InEffort, float InEffortPhase, bool bInShovelMode = false);
    void ApplySnowWalkStepPreview(float StepDistanceCm, float InSpeedScale, float InEffort, float InEffortPhase, bool bResetPhase = false);
    float GetForwardInput() const { return LastForwardInput; }
    float GetWalkBobVerticalCm() const { return CurrentBobZ; }
    float GetWalkBobLateralCm() const { return CurrentBobY; }
    float GetWalkBobRollDeg() const { return CurrentBobRoll; }
    float GetActiveCameraFov() const;
    void ResetViewMotion();
    UCameraComponent* GetView() const { return View; }

private:
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UCameraComponent> View;

    FVector PreviousPosition = FVector::ZeroVector;
    float BobPhase = 0;
    float BobEnvelope = 0;
    float RunEnvelope = 0;
    float SnowCameraBlend = 0.0f;
    float CurrentBobY = 0.0f;
    float CurrentBobZ = 0.0f;
    float CurrentBobRoll = 0.0f;
    float CurrentBobPitch = 0.0f;
    float LastForwardInput = 0;
    float SnowSpeedScale = 1.0f;
    float SnowEffort = 0.0f;
    float SnowEffortPhase = 0.0f;
    bool bMotionRequested = false;
    bool bRunRequested = false;
    bool bShovelModeActive = false;
};
