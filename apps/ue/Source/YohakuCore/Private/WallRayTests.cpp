#include "SceneDocument.h"
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuWallRay, "Yohaku.Core.WallRay",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuWallRay::RunTest(const FString &)
{
    using namespace Yohaku;
    // 4 m x 3 m room; walls run counter-clockwise, so each wall's inside is on its left.
    FScene S;
    S.Rooms.Reset(); // a new scene starts with a default 5 m x 4 m room
    S.Rooms.Add(FRoom::Rectangle(0, 0, 4000, 3000, TEXT("Room")));
    const auto Ws = Walls(S);
    const double Height = S.Rooms[0].Height;
    FWallSegment W;
    FVector2D At;
    auto IsWall = [&](int32 Index) { return W.Id == S.Rooms[0].Walls[Index].Id; };

    TestTrue(TEXT("From inside, the ray hits the wall it points at"),
             FirstWallOnRay(Ws, {2000, 1500, 1500}, {1, 0, -.1}, false, W, At) && IsWall(1) &&
                 At.Equals({4000, 1500}, .001));
    // Edit-view camera outside the room, south of it: the near (south) wall is cut away, so the
    // ray reaches the far wall's inside face, exactly as the user sees it.
    TestTrue(TEXT("A wall seen from outside its room is skipped (cutaway)"),
             FirstWallOnRay(Ws, {2000, -3000, 1500}, {0, 1, -.05}, false, W, At) && IsWall(2) &&
                 FMath::IsNearlyEqual(At.Y, 3000., .001));
    TestTrue(TEXT("All sides counts the near wall too (walking view)"),
             FirstWallOnRay(Ws, {2000, -3000, 1500}, {0, 1, -.05}, true, W, At) && IsWall(0));
    TestFalse(TEXT("Above the wall top misses"), FirstWallOnRay(Ws, {2000, 1500, Height + 500}, {1, 0, .2}, false, W, At));
    TestFalse(TEXT("Pointing away misses"), FirstWallOnRay(Ws, {2000, -3000, 1500}, {0, -1, 0}, false, W, At));
    // The answer depends only on the layout, so a doorway cut by a preview can never change it.
    FWallSegment Again;
    FVector2D AgainAt;
    FirstWallOnRay(Ws, {2000, 1500, 1500}, {1, .2, -.1}, false, W, At);
    FirstWallOnRay(Ws, {2000, 1500, 1500}, {1, .2, -.1}, false, Again, AgainAt);
    TestTrue(TEXT("Same ray, same wall and point"), W.Id == Again.Id && At.Equals(AgainAt));
    return true;
}
#endif
