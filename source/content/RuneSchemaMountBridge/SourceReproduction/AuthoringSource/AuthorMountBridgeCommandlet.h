#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "AuthorMountBridgeCommandlet.generated.h"

UCLASS()
class UAuthorMountBridgeCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
    virtual int32 Main(const FString& Params) override;
};
