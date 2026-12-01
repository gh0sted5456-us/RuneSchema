#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "AuthorRegionBridgeCommandlet.generated.h"

UCLASS()
class UAuthorRegionBridgeCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
    virtual int32 Main(const FString& Params) override;
};
