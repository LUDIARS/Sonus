// The recipe table (recipe.hpp).
#include "snd/tool/suggest/recipe.hpp"

#include <algorithm>
#include <cstring>

#include "recipe_parts.hpp"

namespace snd::tool::suggest {
namespace {

constexpr Knob Pitch(float min, float max, float def) { return {"pitchHz", min, max, def, true}; }
constexpr Knob Length(float min, float max, float def) { return {"lengthMs", min, max, def, true}; }
constexpr Knob Rate(float min, float max, float def) { return {"rateHz", min, max, def, true}; }
constexpr Knob Bright(float def) { return {"brightness", 0.0f, 1.0f, def, false}; }

std::vector<Recipe> MakeRecipes() {
  using namespace parts;
  return {
      {"explosion", "爆発", "Explosion",
       {"爆発", "explosion", "explode", "爆弾", "ボム", "bomb", "爆音", "ドカン", "どかん", "boom", "blast", "砲撃", "大砲",
        "cannon", "グレネード", "grenade"},
       {Pitch(30, 150, 55), Length(300, 4000, 1400), Bright(0.3f)}, false, Explosion},
      {"hit", "打撃", "Hit",
       {"打撃", "hit", "パンチ", "punch", "キック", "kick", "殴", "叩", "衝撃", "impact", "ヒット", "ぶつか", "bump", "ドア",
        "door", "ノック", "knock", "thud", "落下", "着地", "land"},
       {Pitch(50, 400, 110), Length(40, 800, 180), Bright(0.45f)}, false, Hit},
      {"footstep", "足音", "Footstep",
       {"足音", "footstep", "step", "歩", "走", "walk", "run", "ステップ", "砂利", "gravel"},
       {Pitch(60, 300, 120), Length(30, 300, 90), Bright(0.4f)}, false, Footstep},
      {"whoosh", "風切り音", "Whoosh",
       {"風切り", "whoosh", "swoosh", "swing", "スイング", "振", "剣", "sword", "斬", "slash", "ダッシュ", "dash", "通過",
        "ヒュン", "シュッ"},
       {Length(100, 1500, 350), Bright(0.5f)}, false, Whoosh},
      {"coin", "コイン", "Coin",
       {"コイン", "coin", "pickup", "pick up", "取得", "拾", "アイテム", "item", "お金", "money", "ゲット", "get", "チャリン",
        "ポイント", "point", "score", "スコア"},
       {Pitch(400, 3000, 988), Length(100, 1000, 380), Bright(0.9f)}, false, Coin},
      {"jump", "ジャンプ", "Jump",
       {"ジャンプ", "jump", "跳", "飛び", "ぴょん", "ピョン", "hop", "bounce", "バウンド"},
       {Pitch(120, 1000, 280), Length(80, 700, 260), Bright(0.85f)}, false, Jump},
      {"powerup", "パワーアップ", "Power-up",
       {"パワーアップ", "power up", "powerup", "power-up", "レベルアップ", "level up", "levelup", "強化", "成長", "upgrade",
        "1up", "1-up", "ボーナス", "bonus", "クリア", "clear", "成功", "success", "達成"},
       {Pitch(200, 1500, 440), Length(300, 2500, 900), Bright(0.8f)}, false, PowerUp},
      {"laser", "レーザー", "Laser",
       {"レーザー", "laser", "ビーム", "beam", "射撃", "shoot", "shot", "ショット", "弾", "bullet", "発射", "fire!", "銃",
        "gun", "blaster", "ピュン", "光線"},
       {Pitch(400, 5000, 1800), Length(60, 700, 220), Bright(0.7f)}, false, Laser},
      {"hurt", "ダメージ", "Hurt",
       {"ダメージ", "hurt", "damage", "被弾", "痛", "やられ", "負け", "lose", "失敗", "fail", "ミス", "miss", "死", "death",
        "die", "ゲームオーバー", "game over"},
       {Pitch(150, 1200, 520), Length(100, 1200, 420), Bright(0.9f)}, false, Hurt},
      {"click", "クリック", "Click",
       {"クリック", "click", "ui", "選択", "select", "決定", "confirm", "ボタン", "button", "カーソル", "cursor", "タップ",
        "tap", "メニュー", "menu", "カチッ", "tick"},
       {Pitch(500, 5000, 2000), Length(5, 120, 30), Bright(0.2f)}, false, Click},
      {"beep", "ビープ", "Beep",
       {"ビープ", "beep", "電子音", "ピッ", "警告", "warning", "エラー", "error", "通知", "notification", "notify", "ブザー",
        "buzzer", "タイマー", "timer", "カウント"},
       {Pitch(200, 3000, 880), Length(40, 1500, 180), Bright(0.5f)}, false, Beep},
      {"sparkle", "キラキラ", "Sparkle",
       {"キラキラ", "sparkle", "魔法", "magic", "回復", "heal", "shimmer", "twinkle", "星", "star", "妖精", "fairy", "宝石",
        "gem", "ワープ", "warp", "変身"},
       {Pitch(800, 6000, 2400), Length(200, 3000, 1000), Rate(5, 60, 18)}, false, Sparkle},
      {"zap", "電撃", "Zap",
       {"電撃", "zap", "電気", "electric", "ビリビリ", "しびれ", "スパーク", "spark", "雷", "thunder", "ショート", "shock",
        "ノイズ", "glitch", "グリッチ"},
       {Pitch(40, 400, 90), Length(80, 1500, 400), Rate(20, 200, 60), Bright(0.6f)}, false, Zap},
      {"alarm", "アラーム", "Alarm",
       {"アラーム", "alarm", "サイレン", "siren", "警報", "非常", "emergency", "ベル", "bell", "呼び出し", "ring"},
       {Pitch(300, 2500, 880), Rate(0.5f, 12, 3), Bright(0.7f)}, true, Alarm},
      {"wind", "風", "Wind",
       {"風", "wind", "嵐", "storm", "吹雪", "blizzard", "環境音", "ambience", "ambient", "空調", "breeze", "ゴォー", "洞窟",
        "cave", "宇宙", "space"},
       {Rate(0.05f, 2, 0.2f), Bright(0.35f)}, true, Wind},
      {"rain", "雨", "Rain",
       {"雨", "rain", "シャワー", "shower", "水", "water", "滝", "waterfall", "ザー", "砂嵐", "static", "ホワイトノイズ",
        "white noise", "hiss"},
       {Rate(10, 200, 70), Bright(0.5f)}, true, Rain},
      {"fire", "炎", "Fire",
       {"炎", "fire", "火", "焚き火", "たき火", "campfire", "燃", "burn", "パチパチ", "crackle", "暖炉", "fireplace", "松明",
        "torch"},
       {Rate(4, 60, 14), Bright(0.5f)}, true, Fire},
      {"engine", "エンジン", "Engine",
       {"エンジン", "engine", "モーター", "motor", "機械", "machine", "ハム", "hum", "drone", "ドローン", "車", "car", "乗り物",
        "vehicle", "ブーン", "発電", "generator", "宇宙船", "spaceship"},
       {Pitch(30, 250, 70), Rate(0.5f, 30, 8), Bright(0.4f)}, true, Engine},
  };
}

}  // namespace

const std::vector<Recipe>& Recipes() {
  static const std::vector<Recipe> kRecipes = MakeRecipes();
  return kRecipes;
}

const Recipe* FindRecipe(const std::string& id) {
  for (const auto& r : Recipes()) {
    if (id == r.id) return &r;
  }
  return nullptr;
}

KnobValues DefaultKnobs(const Recipe& r) {
  KnobValues v;
  for (const auto& k : r.knobs) v.push_back(k.def);
  return v;
}

int KnobIndex(const Recipe& r, const char* name) {
  for (std::size_t i = 0; i < r.knobs.size(); ++i) {
    if (std::strcmp(r.knobs[i].name, name) == 0) return static_cast<int>(i);
  }
  return -1;
}

PatchSpec Build(const Recipe& r, KnobValues knobs) {
  knobs.resize(r.knobs.size());
  for (std::size_t i = 0; i < knobs.size(); ++i) knobs[i] = std::clamp(knobs[i], r.knobs[i].min, r.knobs[i].max);
  return r.build(knobs);
}

}  // namespace snd::tool::suggest
