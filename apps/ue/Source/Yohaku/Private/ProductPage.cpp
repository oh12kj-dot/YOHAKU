#include "ProductPage.h"
#include "ProductSource.h"
#include "HAL/PlatformProcess.h"
namespace Yohaku
{
bool OpenProductPage(const FString &Url, FString &Error)
{
    FString Canonical;
    if (!ValidateProductUrl(Url,Canonical,Error)) return false;
    FPlatformProcess::LaunchURL(*Canonical,nullptr,&Error);
    return Error.IsEmpty();
}
}
