#include "ArrangementRules.h"
#include "ArrangementStoreIo.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace Yohaku
{
namespace
{
constexpr ERuleKind R = ERuleKind::Research, T = ERuleKind::RuleOfThumb;
// Order and defaults follow the table of ADR-044 section 2.1. bUsedInStage2 follows section 11 (2-1): only the rules that
// change when furniture is moved or turned are scored; the others are shown as "このモードでは変わりません".
const TArray<FArrangementRuleInfo> &Build()
{
    static const TArray<FArrangementRuleInfo> Rules = {
        {TEXT("hue_harmony"), TEXT("色相を揃え、明るさに差をつける"), R, true, false, true, TEXT("家具の色相をそろえ、明るさに差をつけると落ち着いて見えます。")},
        {TEXT("one_off"), TEXT("主役1点だけ色を外す"), R, true, false, true, TEXT("全体は同じ色調にして、主役の1点だけ色を大きく変えます。")},
        {TEXT("colour_ratio"), TEXT("色の割合 60:30:10"), T, true, false, true, TEXT("基本色・主な色・差し色を 60:30:10 に近づけます。")},
        {TEXT("wood_tones"), TEXT("木の色は2〜3種類まで"), T, true, false, true, TEXT("木の色は2〜3種類にして、明るさの差をつけます。")},
        {TEXT("colour_material_limits"), TEXT("色の数・素材の数の上限"), T, true, false, true, TEXT("部屋で使う色と素材の数を増やしすぎません。")},
        {TEXT("tidiness"), TEXT("整理（揃え・向き・まとまり）"), R, true, true, false, TEXT("壁や家具に平行に置き、壁付けの家具は背を壁に付け、関連する家具をまとめます。")},
        {TEXT("floor_third"), TEXT("床の1/3まで"), T, true, false, true, TEXT("家具が床の約1/3を超えないようにします。")},
        {TEXT("focal_visible"), TEXT("主役を入口から見える位置に"), T, true, true, false, TEXT("ベッドやテレビなどの主役が、入口から見えるようにします。")},
        {TEXT("balance"), TEXT("重さのつり合い"), T, true, true, false, TEXT("大きい家具が片側に寄らないようにします。")},
        {TEXT("height_variety"), TEXT("高さの変化"), T, false, false, true, TEXT("家具の高さに変化をつけます。「家具の高さを揃える」と逆の考え方です。")},
        {TEXT("height_align"), TEXT("家具の高さを揃える"), T, true, false, true, TEXT("狭い部屋では家具の高さを揃えて広く見せます。")},
        {TEXT("tall_near_door"), TEXT("背の高い家具は入口側に"), T, true, true, false, TEXT("背の高い家具を入口側に、奥ほど低い家具にします。")},
        {TEXT("window_low"), TEXT("窓の前は低い家具だけ"), T, true, true, false, TEXT("窓の前には、窓の下端より低い家具だけを置きます。")},
        {TEXT("legs_preferred"), TEXT("脚のある家具を優先"), T, true, false, true, TEXT("脚のある家具を選ぶと、床が見えて広く感じます（家具も選ぶモード）。")},
        {TEXT("circulation"), TEXT("通り道で団らんを横切らない"), T, true, true, false, TEXT("出入りの通り道が、くつろぐ場所や食卓を横切らないようにします。")},
        {TEXT("conversation_distance"), TEXT("会話の距離"), T, true, true, false, TEXT("向かい合う席の間を1.2〜2.4mにします。")},
        {TEXT("coffee_table"), TEXT("センターテーブルの大きさと距離"), T, true, true, false, TEXT("テーブルの幅はソファの約2/3、ソファから40〜45cm離します。")},
        {TEXT("oversize_penalty"), TEXT("部屋に対して大きすぎる家具"), T, true, false, false, TEXT("部屋に対して大きすぎる家具の点数を下げます。")},
        {TEXT("colour_repeat"), TEXT("同じ色を2〜3か所で繰り返す"), T, true, true, false, TEXT("同じ色の家具を、部屋の離れた2〜3か所に置きます。")},
        {TEXT("tv_glare"), TEXT("テレビの画面に窓を映さない"), T, true, true, false, TEXT("座る位置から見て、テレビの画面に窓が映り込まないようにします。")},
        {TEXT("desk_window"), TEXT("机は窓の横"), T, true, true, false, TEXT("机は窓の横に置き、利き手と反対側から光が入るようにします。")},
        {TEXT("pendant_over_table"), TEXT("ペンダントはテーブルの真上"), T, true, true, false, TEXT("ペンダント照明は、テーブルの中心の真上、天板から60〜80cmに吊ります。")},
        {TEXT("window_sightline"), TEXT("入口から窓への視線の抜け"), R, true, true, false, TEXT("入口から窓まで、背の高い家具でさえぎらないようにします。")},
        {TEXT("no_back_to_door"), TEXT("入口に背を向けない席"), T, true, true, false, TEXT("座ったとき、入口に背を向けない向きにします。")},
        {TEXT("round_furniture"), TEXT("丸い家具を1つ足す"), R, true, false, true, TEXT("丸い家具を1つ足すと、部屋がやわらかい印象になります。")},
        {TEXT("plants"), TEXT("観葉植物を足す"), R, true, false, true, TEXT("観葉植物を足すと、気分がよくなります。")},
        {TEXT("clearances"), TEXT("通路の幅・テレビとの距離"), T, true, true, false, TEXT("通路は600mm以上あけ、テレビから座る位置まで画面の高さの約3倍にします。")},
        {TEXT("light_colour_temp"), TEXT("照明の色温度を用途で決める"), R, true, true, false, TEXT("くつろぐ場所は暖かい色、作業する場所は白い色にします。")},
        {TEXT("light_wall_wash"), TEXT("壁を照らす光を足す"), R, true, true, false, TEXT("壁を照らす光を足すと、明るく広く見えます。")},
        {TEXT("facing_coherence"), TEXT("向きの整合"), T, true, true, false, TEXT("ソファ・肘掛け椅子をテレビやローテーブルに向け、壁を向かせず、ソファ・ローテーブル・テレビ台をまとめます。")},
        {TEXT("kitchen_dining_distance"), TEXT("キッチンとダイニングテーブルの距離"), T, true, true, false, TEXT("キッチンの正面の中心からダイニングテーブルまで0.9〜2.5mにします。")},
        {TEXT("fridge_door"), TEXT("冷蔵庫の扉"), T, true, true, false, TEXT("冷蔵庫の両横に100mmずつ空けて、扉が開くようにします。")},
        {TEXT("taste_learned"), TEXT("好み（学習）"), T, true, false, true, TEXT("選んだ案・評価・写真から学んだ見た目の好みに近い組み合わせの点数を上げます（家具も選ぶモード）。")},
        {TEXT("finishes"), TEXT("壁・天井・床の仕上げも提案する"), R, false, false, false, TEXT("壁・天井・床の仕上げも案に含めます（賃貸では初期オフ）。")},
    };
    return Rules;
}
constexpr const TCHAR *OppositeA = TEXT("height_variety"), *OppositeB = TEXT("height_align");
} // namespace

const TArray<FArrangementRuleInfo> &ArrangementRuleInfos() { return Build(); }
const FArrangementRuleInfo *FindArrangementRule(const FString &Key)
{
    for (const FArrangementRuleInfo &Info : Build())
        if (Key == Info.Key) return &Info;
    return nullptr;
}

bool ArrangementRuleIsSetRule(const FString &Key)
{
    const FArrangementRuleInfo *Info = FindArrangementRule(Key);
    return Info && Info->bSetRule;
}
bool ArrangementRuleUsedInSelect(const FString &Key)
{
    const FArrangementRuleInfo *Info = FindArrangementRule(Key);
    return Info && (Info->bUsedInStage2 || ArrangementRuleIsSetRule(Key));
}

FArrangementSettings::FArrangementSettings()
{
    for (const FArrangementRuleInfo &Info : Build())
    {
        On.Add(Info.Key, Info.bDefaultOn);
        Weight.Add(Info.Key, 1.0);
    }
}
bool FArrangementSettings::IsOn(const FString &Key) const
{
    const bool *V = On.Find(Key);
    return V && *V;
}
double FArrangementSettings::WeightOf(const FString &Key) const
{
    const double *V = Weight.Find(Key);
    return V ? *V : 1.0;
}
double FArrangementSettings::MultiplierOf(const FString &Key) const
{
    const double *V = Multiplier.Find(Key);
    return V ? *V : 1.0;
}
bool FArrangementSettings::HasTaste() const
{
    for (const auto &P : TasteWeight)
        if (P.Value != 0) return true;
    return false;
}
void FArrangementSettings::ResetOnOff()
{
    for (const FArrangementRuleInfo &Info : Build()) On.Add(Info.Key, Info.bDefaultOn);
}
bool FArrangementSettings::HeightRulesConflict() const { return IsOn(OppositeA) && IsOn(OppositeB); }

FString FArrangementSettings::DefaultPath() { return PreferencesPath(TEXT("arrangement-rules.json")); }

FString FArrangementSettings::ToJson() const
{
    TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("schema"), 1);
    Root->SetStringField(TEXT("handedness"), Hand == EHandedness::Right ? TEXT("right") : TEXT("left"));
    TSharedRef<FJsonObject> Rules = MakeShared<FJsonObject>();
    for (const FArrangementRuleInfo &Info : Build())
    {
        TSharedRef<FJsonObject> One = MakeShared<FJsonObject>();
        One->SetBoolField(TEXT("on"), IsOn(Info.Key));
        One->SetNumberField(TEXT("weight"), WeightOf(Info.Key));
        Rules->SetObjectField(Info.Key, One);
    }
    Root->SetObjectField(TEXT("rules"), Rules);
    FString Out;
    const auto Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out);
    FJsonSerializer::Serialize(Root, Writer);
    return Out;
}

bool FArrangementSettings::FromJson(const FString &Json, FString &Error)
{
    *this = FArrangementSettings();
    TSharedPtr<FJsonObject> Root;
    FString Hand_;
    const TSharedPtr<FJsonObject> *Rules = nullptr;
    if (!ParseSchema1Root(Json, Root, Error)) return false;
    if (!Root->TryGetStringField(TEXT("handedness"), Hand_) || (Hand_ != TEXT("right") && Hand_ != TEXT("left"))) { Error = TEXT("handedness"); return false; }
    if (!Root->TryGetObjectField(TEXT("rules"), Rules) || !Rules) { Error = TEXT("rules"); return false; }
    FArrangementSettings Read;
    Read.Hand = Hand_ == TEXT("left") ? EHandedness::Left : EHandedness::Right;
    for (const auto &Pair : (*Rules)->Values)
    {
        const FString Key(*Pair.Key);
        if (!FindArrangementRule(Key)) continue; // a rule of a newer version: ignored, not an error
        const TSharedPtr<FJsonObject> One = Pair.Value.IsValid() && Pair.Value->Type == EJson::Object ? Pair.Value->AsObject() : nullptr;
        bool bOn = false;
        double W = 0;
        if (!One.IsValid() || !One->TryGetBoolField(TEXT("on"), bOn) || !One->TryGetNumberField(TEXT("weight"), W) || !FMath::IsFinite(W) || W < 0 || W > 10)
        { Error = TEXT("rule ") + Key; return false; }
        Read.On.Add(Key, bOn);
        Read.Weight.Add(Key, W);
    }
    *this = Read;
    return true;
}

bool FArrangementSettings::Load(const FString &Path, FString &Error)
{
    *this = FArrangementSettings();
    FString Json;
    if (ReadStoreJson(Path, Json, Error) != EStoreRead::Loaded) return Error.IsEmpty();
    if (!FromJson(Json, Error)) { *this = FArrangementSettings(); return false; }
    return true;
}

bool FArrangementSettings::Save(const FString &Path, FString &Error) const { return SaveStoreJson(Path, ToJson(), Error); }
} // namespace Yohaku
