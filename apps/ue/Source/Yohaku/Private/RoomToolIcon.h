#pragma once
#include "Widgets/SLeafWidget.h"
#include "Rendering/DrawElementTypes.h"
#include "RoomEditorStyle.h"

// Drawn locally so the tools do not depend on the installed font's symbol coverage.
// Shapes are authored on a 40x40 grid and scaled to the requested size.
class SRoomToolIcon : public SLeafWidget
{
  public:
    SLATE_BEGIN_ARGS(SRoomToolIcon) : _Size(40.f), _Tint(YohakuUI::Ink)
    {
    }
    SLATE_ARGUMENT(FString, Symbol)
    SLATE_ARGUMENT(float, Size)
    SLATE_ATTRIBUTE(FLinearColor, Tint)
    SLATE_END_ARGS()
    void Construct(const FArguments &Args)
    {
        Symbol = Args._Symbol;
        Size = Args._Size;
        Tint = Args._Tint;
    }
    FVector2D ComputeDesiredSize(float) const override
    {
        return {Size, Size};
    }
    int32 OnPaint(const FPaintArgs &, const FGeometry &G, const FSlateRect &, FSlateWindowElementList &E, int32 Layer,
                  const FWidgetStyle &, bool) const override
    {
        const double K = FMath::Min(G.GetLocalSize().X, G.GetLocalSize().Y) / 40.;
        const FLinearColor Color = Tint.Get();
        const float Thickness = FMath::Max(1.4f, float(1.9 * K));
        auto Line = [&](TArray<FVector2D> P) {
            for (auto &V : P)
                V *= K;
            FSlateDrawElement::MakeLines(E, Layer, G.ToPaintGeometry(), P, ESlateDrawEffect::None, Color, true,
                                         Thickness);
        };
        auto Rect = [&](double X, double Y, double W, double H) {
            Line({{X, Y}, {X + W, Y}, {X + W, Y + H}, {X, Y + H}, {X, Y}});
        };
        auto Arc = [&](FVector2D C, double R, double From, double To) {
            TArray<FVector2D> P;
            for (int32 I = 0; I <= 20; ++I)
            {
                double T = FMath::DegreesToRadians(FMath::Lerp(From, To, I / 20.));
                P.Add(C + R * FVector2D(FMath::Cos(T), FMath::Sin(T)));
            }
            Line(P);
        };
        const FString &S = Symbol;
        if (S == TEXT("wall"))
        {
            Line({{7, 33}, {7, 22}, {30, 6}, {34, 8}, {34, 19}, {11, 35}, {7, 33}});
            Line({{7, 22}, {11, 24}, {34, 8}});
            Line({{11, 24}, {11, 35}});
        }
        else if (S == TEXT("eraser"))
        {
            Line({{6, 25}, {23, 7}, {35, 19}, {19, 35}, {15, 35}, {6, 25}});
            Line({{14, 17}, {26, 29}});
            Line({{19, 35}, {36, 35}});
        }
        else if (S == TEXT("hammer"))
        {
            Line({{8, 15}, {20, 3}, {27, 10}, {15, 22}, {8, 15}});
            Line({{21, 16}, {36, 31}, {32, 35}, {17, 20}});
        }
        else if (S == TEXT("move"))
        {
            Line({{3, 20}, {37, 20}});
            Line({{20, 3}, {20, 37}});
            Line({{9, 14}, {3, 20}, {9, 26}});
            Line({{31, 14}, {37, 20}, {31, 26}});
            Line({{14, 9}, {20, 3}, {26, 9}});
            Line({{14, 31}, {20, 37}, {26, 31}});
        }
        else if (S == TEXT("dropper"))
        {
            Line({{7, 33}, {9, 25}, {25, 9}, {31, 15}, {15, 31}, {7, 33}});
            Line({{21, 5}, {35, 19}});
            Line({{26, 10}, {32, 4}, {37, 9}, {31, 15}});
        }
        else if (S == TEXT("room"))
        {
            Rect(5, 5, 30, 30);
            Line({{5, 20}, {16, 20}});
            Line({{24, 20}, {35, 20}});
        }
        else if (S == TEXT("polygon"))
        {
            Line({{5, 35}, {5, 5}, {21, 5}, {35, 19}, {35, 35}, {5, 35}});
            for (FVector2D P : {FVector2D(5, 5), FVector2D(21, 5), FVector2D(35, 19)})
                Rect(P.X - 2.5, P.Y - 2.5, 5, 5);
        }
        else if (S == TEXT("wallmove"))
        {
            Line({{4, 20}, {36, 20}});
            Line({{11, 13}, {4, 20}, {11, 27}});
            Line({{29, 13}, {36, 20}, {29, 27}});
            Line({{20, 6}, {20, 34}});
        }
        else if (S == TEXT("door"))
        {
            Line({{7, 35}, {7, 5}, {32, 5}, {32, 11}});
            Line({{7, 35}, {30, 35}});
            Arc({7, 35}, 23, -90, 0);
        }
        else if (S == TEXT("win-generic"))
        {
            Rect(5, 8, 30, 24);
            Line({{20, 8}, {20, 32}});
            Line({{5, 20}, {35, 20}});
        }
        else if (S == TEXT("win-full"))
        {
            Rect(6, 3, 28, 34);
            Line({{20, 3}, {20, 37}});
            Line({{10, 22}, {16, 22}});
            Line({{24, 18}, {30, 18}});
        }
        else if (S == TEXT("win-waist"))
        {
            Rect(4, 9, 32, 18);
            Line({{20, 9}, {20, 27}});
            Line({{2, 31}, {38, 31}});
        }
        else if (S == TEXT("win-fixed"))
        {
            Rect(7, 6, 26, 28);
            Rect(11, 10, 18, 20);
        }
        else if (S == TEXT("win-casement"))
        {
            Rect(10, 4, 20, 32);
            Line({{10, 4}, {30, 20}, {10, 36}});
        }
        else if (S == TEXT("column"))
        {
            Rect(10, 9, 20, 27);
            Line({{10, 9}, {17, 4}, {36, 4}, {36, 30}, {30, 36}});
            Line({{30, 9}, {36, 4}});
        }
        else if (S == TEXT("sofa"))
        {
            Rect(6, 9, 28, 15);
            Rect(3, 18, 5, 15);
            Rect(32, 18, 5, 15);
            Line({{8, 27}, {32, 27}});
            Line({{20, 9}, {20, 24}});
            Line({{6, 33}, {6, 37}});
            Line({{34, 33}, {34, 37}});
        }
        else if (S == TEXT("plus"))
        {
            Line({{7, 20}, {33, 20}});
            Line({{20, 7}, {20, 33}});
        }
        else if (S == TEXT("link"))
        {
            Rect(5, 9, 30, 22);
            Line({{5, 15}, {35, 15}});
            Line({{20, 20}, {20, 28}});
            Line({{16, 24}, {24, 24}});
        }
        else if (S == TEXT("spark"))
        {
            Line({{18, 4}, {21, 15}, {32, 18}, {21, 21}, {18, 32}, {15, 21}, {4, 18}, {15, 15}, {18, 4}});
            Line({{31, 26}, {31, 36}});
            Line({{26, 31}, {36, 31}});
        }
        else if (S == TEXT("library"))
        {
            Rect(5, 5, 13, 13);
            Rect(22, 5, 13, 13);
            Rect(5, 22, 13, 13);
            Rect(22, 22, 13, 13);
        }
        else if (S == TEXT("arealight"))
        {
            Rect(10, 10, 20, 20);
            for (int32 I = 0; I < 8; ++I)
            {
                double T = I * UE_DOUBLE_PI / 4;
                FVector2D D(FMath::Cos(T), FMath::Sin(T));
                Line({FVector2D(20, 20) + D * 15, FVector2D(20, 20) + D * 19});
            }
        }
        else if (S == TEXT("ceiling-light"))
        {
            // Ceiling line, a flat round fixture under it, and light falling below.
            Line({{4, 8}, {36, 8}});
            Line({{9, 9}, {9, 14}, {31, 14}, {31, 9}});
            for (const double X : {12., 20., 28.})
                Line({{X, 19}, {X + (X - 20) * .4, 30}});
        }
        else if (S == TEXT("pendant"))
        {
            Line({{4, 5}, {36, 5}});
            Line({{20, 5}, {20, 17}});
            Line({{11, 27}, {16, 18}, {24, 18}, {29, 27}, {11, 27}});
            Arc({20, 31}, 3, 0, 360);
        }
        else if (S == TEXT("door-sliding"))
        {
            // Doorway with a panel beside it and an arrow along the wall.
            Line({{6, 35}, {6, 6}, {22, 6}, {22, 35}});
            Line({{16, 9}, {33, 9}, {33, 35}, {16, 35}});
            Line({{20, 22}, {30, 22}});
            Line({{26, 18}, {30, 22}, {26, 26}});
        }
        else if (S == TEXT("closet"))
        {
            // Two leaves meeting in the middle with small knobs.
            Line({{7, 35}, {7, 5}, {33, 5}, {33, 35}, {7, 35}});
            Line({{20, 5}, {20, 35}});
            Arc({17, 21}, 1.5, 0, 360);
            Arc({23, 21}, 1.5, 0, 360);
        }
        else if (S == TEXT("door-entrance"))
        {
            // Tall heavy door with a long vertical bar handle and a step.
            Line({{10, 33}, {10, 4}, {30, 4}, {30, 33}});
            Line({{25, 12}, {25, 26}});
            Line({{5, 36}, {35, 36}});
        }
        else if (S == TEXT("bulb"))
        {
            Arc({20, 16}, 10, 140, 400);
            Line({{14, 23}, {15, 29}, {25, 29}, {26, 23}});
            Line({{16, 33}, {24, 33}});
            Line({{18, 37}, {22, 37}});
        }
        else if (S == TEXT("switch"))
        {
            // Wall switch plate with a rocker.
            Line({{11, 5}, {29, 5}, {29, 35}, {11, 35}, {11, 5}});
            Line({{16, 12}, {24, 12}, {24, 28}, {16, 28}, {16, 12}});
            Line({{16, 20}, {24, 20}});
        }
        else if (S == TEXT("sun"))
        {
            Arc({20, 20}, 7, 0, 360);
            for (int32 I = 0; I < 8; ++I)
            {
                double T = I * UE_DOUBLE_PI / 4;
                FVector2D D(FMath::Cos(T), FMath::Sin(T));
                Line({FVector2D(20, 20) + D * 11, FVector2D(20, 20) + D * 16});
            }
        }
        else if (S == TEXT("house"))
        {
            Line({{4, 19}, {20, 5}, {36, 19}});
            Line({{9, 15}, {9, 35}, {31, 35}, {31, 15}});
            Rect(16, 23, 8, 12);
        }
        else if (S == TEXT("roller"))
        {
            Rect(6, 5, 24, 10);
            Line({{30, 10}, {35, 10}, {35, 20}, {20, 20}, {20, 25}});
            Rect(17, 25, 6, 12);
        }
        else if (S == TEXT("floor"))
        {
            Line({{2, 28}, {20, 18}, {38, 28}, {20, 38}, {2, 28}});
            Line({{11, 23}, {29, 33}});
            Line({{29, 23}, {11, 33}});
        }
        else if (S == TEXT("wallpaint"))
        {
            Rect(6, 4, 28, 32);
            Line({{6, 14}, {34, 14}});
            Line({{6, 24}, {34, 24}});
            Line({{20, 4}, {20, 14}});
            Line({{13, 14}, {13, 24}});
            Line({{27, 14}, {27, 24}});
            Line({{20, 24}, {20, 36}});
        }
        else if (S == TEXT("undo") || S == TEXT("redo"))
        {
            const bool Undo = S == TEXT("undo");
            TArray<FVector2D> P;
            for (int32 I = 0; I <= 20; ++I)
            {
                double T = FMath::DegreesToRadians(FMath::Lerp(-90., 120., I / 20.));
                FVector2D V = FVector2D(20, 22) + 11 * FVector2D(FMath::Cos(T), FMath::Sin(T));
                P.Add(Undo ? FVector2D(40 - V.X, V.Y) : V);
            }
            Line(P);
            auto Head = [&](FVector2D A, FVector2D B, FVector2D C) {
                if (Undo)
                {
                    A.X = 40 - A.X;
                    B.X = 40 - B.X;
                    C.X = 40 - C.X;
                }
                Line({A, B, C});
            };
            Head({14, 6}, {20, 11}, {14, 16});
        }
        else if (S == TEXT("save"))
        {
            Line({{6, 6}, {29, 6}, {34, 11}, {34, 34}, {6, 34}, {6, 6}});
            Rect(12, 6, 14, 9);
            Rect(11, 22, 18, 12);
        }
        else if (S == TEXT("folder"))
        {
            Line({{4, 32}, {4, 8}, {15, 8}, {18, 12}, {36, 12}, {36, 32}, {4, 32}});
            Line({{4, 17}, {36, 17}});
        }
        else if (S == TEXT("cursor"))
        {
            Line({{10, 5}, {10, 32}, {17, 25}, {22, 36}, {26, 34}, {21, 23}, {31, 23}, {10, 5}});
        }
        else if (S == TEXT("check"))
        {
            Line({{8, 21}, {16, 29}, {33, 11}});
        }
        else if (S == TEXT("checklist"))
        {
            Line({{5, 10}, {8, 13}, {13, 7}});
            Line({{5, 20}, {8, 23}, {13, 17}});
            Line({{5, 30}, {8, 33}, {13, 27}});
            Line({{18, 10}, {35, 10}});
            Line({{18, 20}, {35, 20}});
            Line({{18, 30}, {35, 30}});
        }
        else if (S == TEXT("overview"))
        {
            Line({{20, 4}, {35, 12}, {35, 28}, {20, 36}, {5, 28}, {5, 12}, {20, 4}});
            Line({{5, 12}, {20, 20}, {35, 12}});
            Line({{20, 20}, {20, 36}});
        }
        else if (S == TEXT("top"))
        {
            Rect(6, 6, 28, 28);
            Line({{6, 18}, {22, 18}, {22, 34}});
            Arc({20, 20}, 2, 0, 360);
        }
        else if (S == TEXT("walk"))
        {
            Arc({21, 7}, 3.5, 0, 360);
            Line({{21, 12}, {18, 23}, {23, 29}, {24, 37}});
            Line({{18, 23}, {13, 36}});
            Line({{12, 19}, {20, 15}, {27, 21}});
        }
        else if (S == TEXT("eye"))
        {
            TArray<FVector2D> Top, Bottom;
            for (int32 I = 0; I <= 16; ++I)
            {
                const double X = FMath::Lerp(4., 36., I / 16.);
                const double Y = 11 * FMath::Sin(UE_DOUBLE_PI * I / 16.);
                Top.Add({X, 20 - Y});
                Bottom.Add({X, 20 + Y});
            }
            Line(Top);
            Line(Bottom);
            Arc({20, 20}, 5, 0, 360);
        }
        else if (S == TEXT("eye-off"))
        {
            TArray<FVector2D> Top, Bottom;
            for (int32 I = 0; I <= 16; ++I)
            {
                const double X = FMath::Lerp(4., 36., I / 16.);
                const double Y = 11 * FMath::Sin(UE_DOUBLE_PI * I / 16.);
                Top.Add({X, 20 - Y});
                Bottom.Add({X, 20 + Y});
            }
            Line(Top);
            Line(Bottom);
            Arc({20, 20}, 5, 0, 360);
            Line({{7, 33}, {33, 7}});
        }
        else if (S == TEXT("fullscreen") || S == TEXT("fullscreen-exit"))
        {
            // Four corner brackets: pointing out to enter, pointing in to leave.
            const bool Out = S == TEXT("fullscreen");
            for (const FVector2D Corner : {FVector2D(8, 8), FVector2D(32, 8), FVector2D(8, 32), FVector2D(32, 32)})
            {
                const FVector2D Dir(Corner.X < 20 ? 1 : -1, Corner.Y < 20 ? 1 : -1);
                const FVector2D P = Out ? Corner : Corner + Dir * 8;
                const FVector2D Arm = Out ? Dir * 8 : -Dir * 8;
                Line({P + FVector2D(Arm.X, 0), P, P + FVector2D(0, Arm.Y)});
            }
        }
        else if (S == TEXT("help"))
        {
            Arc({20, 20}, 14, 0, 360);
            Arc({20, 16}, 5, 180, 400);
            Line({{20 + 5 * FMath::Cos(FMath::DegreesToRadians(40.)), 16 + 5 * FMath::Sin(FMath::DegreesToRadians(40.))}, {20, 22}, {20, 25}});
            Line({{20, 28.5}, {20, 30}});
        }
        else if (S == TEXT("gear"))
        {
            Arc({20, 20}, 6, 0, 360);
            Arc({20, 20}, 12, 0, 360);
            for (int32 I = 0; I < 8; ++I)
            {
                double T = I * UE_DOUBLE_PI / 4;
                FVector2D D(FMath::Cos(T), FMath::Sin(T));
                Line({FVector2D(20, 20) + D * 12, FVector2D(20, 20) + D * 17});
            }
        }
        else if (S == TEXT("close"))
        {
            Line({{10, 10}, {30, 30}});
            Line({{30, 10}, {10, 30}});
        }
        else if (S == TEXT("chevron-down") || S == TEXT("chevron-up"))
        {
            if (S == TEXT("chevron-down"))
                Line({{9, 15}, {20, 26}, {31, 15}});
            else
                Line({{9, 25}, {20, 14}, {31, 25}});
        }
        else if (S == TEXT("dots"))
        {
            for (double X : {9., 20., 31.})
                Arc({X, 20}, 2, 0, 360);
        }
        else if (S == TEXT("copy"))
        {
            Rect(13, 13, 21, 21);
            Line({{8, 27}, {6, 27}, {6, 6}, {27, 6}, {27, 8}});
        }
        else if (S == TEXT("trash"))
        {
            Line({{6, 10}, {34, 10}});
            Line({{15, 10}, {15, 5}, {25, 5}, {25, 10}});
            Line({{9, 10}, {11, 36}, {29, 36}, {31, 10}});
            Line({{17, 16}, {17, 30}});
            Line({{23, 16}, {23, 30}});
        }
        else if (S == TEXT("swap"))
        {
            Line({{6, 13}, {33, 13}});
            Line({{27, 7}, {33, 13}, {27, 19}});
            Line({{34, 27}, {7, 27}});
            Line({{13, 21}, {7, 27}, {13, 33}});
        }
        return Layer;
    }

  private:
    FString Symbol;
    float Size = 40.f;
    TAttribute<FLinearColor> Tint;
};
