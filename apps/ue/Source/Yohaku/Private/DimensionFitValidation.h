#pragma once
#include "ProductSource.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
namespace Yohaku
{
inline bool ValidateDimensionFit(const TSharedPtr<FJsonObject> &O,const FProductSource &P,const FVector &Size,FString *Serialized=nullptr)
{
    if(!O||O->Values.Num()!=8)return false;
    FString Scope,Method,Evidence,Axis;const TArray<TSharedPtr<FJsonValue>> *Axes;
    FVector Source,Span,Scale,Fitted;
    auto Vector=[&](const TCHAR *Key,FVector &Out) {
        const TArray<TSharedPtr<FJsonValue>> *V;
        if(!O->TryGetArrayField(Key,V)||V->Num()!=3)return false;
        for(int32 I=0;I<3;++I)if(!(*V)[I]->TryGetNumber(Out[I])||!FMath::IsFinite(Out[I])||Out[I]<=0||Out[I]>60000)return false;
        return true;
    };
    if(!O->TryGetStringField(TEXT("heightScope"),Scope)||Scope!=TEXT("component")||
       !O->TryGetStringField(TEXT("method"),Method)||Method!=TEXT("partial-height-width-reference")||
       !O->TryGetStringField(TEXT("evidence"),Evidence)||Evidence!=P.AlternateConfiguration.TrimStartAndEnd().Left(1000)||
       !Evidence.Contains(TEXT("背"))||!Evidence.Contains(TEXT("高さ"))||
       !(Evidence.Contains(TEXT("本体"))||Evidence.Contains(TEXT("ベース"))||Evidence.Contains(TEXT("座面")))||
       !Vector(TEXT("sourceSizeMm"),Source)||!Source.Equals({P.WidthMm,P.DepthMm,P.HeightMm},.001)||
       !Vector(TEXT("rawAlignedSpan"),Span)||Span.GetMin()<=.01||!Vector(TEXT("axisScale"),Scale)||
       !Vector(TEXT("fittedSizeMm"),Fitted)||!Fitted.Equals(Size,.001)||!Fitted.Equals(Span*Scale,.001)||
       FMath::Abs(Scale.Z-Scale.X)>.000001*FMath::Max(1.,Scale.X)||FMath::Abs(Size.X-Source.X)>.001||FMath::Abs(Size.Y-Source.Y)>.001||
       Size.Z<=Source.Z||Size.Z>FMath::Min(30000.,Source.Z*4)||
       !O->TryGetArrayField(TEXT("estimatedAxes"),Axes)||Axes->Num()!=1||!(*Axes)[0]->TryGetString(Axis)||Axis!=TEXT("height"))return false;
    if(Serialized) { Serialized->Reset();FJsonSerializer::Serialize(O.ToSharedRef(),TJsonWriterFactory<>::Create(Serialized)); }
    return true;
}
}
