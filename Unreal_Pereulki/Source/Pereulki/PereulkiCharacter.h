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
    void Walk(const FVector2D& Direction, bool bRun);
    void SetSnowPushState(float InSpeedScale, bool bInShovelMode);
    float GetForwardInput() const { return LastForwardInput; }
    float GetActiveCameraFov() const;
    void ResetViewMotion();
    UCameraComponent* GetView() const { return View; }

private:
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UCameraComponent> View;

    float SnowCameraBlend = 0.0f;
    float LastForwardInput = 0;
    float SnowSpeedScale = 1.0f;
    bool bRunRequested = false;
    bool bShovelModeActive = false;
};
