#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/ui/Popup.hpp>
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>
#include <random>

using namespace geode::prelude;

enum class DecoStyle { AtmosphericArt = 0, ModernContrast = 1, NeonOverdrive = 2 };
struct BeatEvent { float timeSec; float energy; float bass; bool isStrong; };

static bool g_liveClickBuild = false;
static DecoStyle g_liveStyle = DecoStyle::AtmosphericArt;
static float g_liveLastBuiltX = 15.0f;
static float g_liveCurrentY = 15.0f;
static int g_liveStepCount = 0;

float snapGrid(float val) {
    return std::round((val - 15.0f) / 30.0f) * 30.0f + 15.0f;
}

std::string buildSingleSegment(float& prevEndX, float& currentY, float targetClickX, bool isStrong, DecoStyle style, int stepIdx);

class $modify(LiveBuildGameLayer, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
        if (!down || !isPlayer1 || !g_liveClickBuild || !this->m_player1) return;

        auto* editor = LevelEditorLayer::get();
        if (!editor) return;

        float playerX = this->m_player1->getPositionX();
        if (playerX <= g_liveLastBuiltX + 45.0f) return;

        // First click initializes the color triggers and safe starting runway
        std::string chunkStr;
        if (g_liveStepCount == 0) {
            if (style == DecoStyle::AtmosphericArt) {
                chunkStr += "1,899,2,15,3,330,7,18,8,20,9,28,10,0,23,1000;1,899,2,15,3,300,7,10,8,12,9,16,10,0,23,1001;";
                chunkStr += "1,899,2,15,3,270,7,235,8,240,9,245,10,0,23,1;1,899,2,15,3,240,7,22,8,25,9,35,10,0,23,2;";
                chunkStr += "1,899,2,15,3,210,7,255,8,210,9,120,10,0,23,3;1,899,2,15,3,180,7,32,8,36,9,48,10,0,23,4;";
            } else if (g_liveStyle == DecoStyle::ModernContrast) {
                chunkStr += "1,899,2,15,3,330,7,15,8,22,9,42,10,0,23,1000;1,899,2,15,3,300,7,10,8,14,9,28,10,0,23,1001;";
                chunkStr += "1,899,2,15,3,270,7,255,8,255,9,255,10,0,23,1;1,899,2,15,3,240,7,26,8,36,9,66,10,0,23,2;";
                chunkStr += "1,899,2,15,3,210,7,255,8,85,9,115,10,0,23,3;1,899,2,15,3,180,7,22,8,32,9,58,10,0,23,4;";
            } else {
                chunkStr += "1,899,2,15,3,330,7,16,8,10,9,32,10,0,23,1000;1,899,2,15,3,300,7,10,8,6,9,20,10,0,23,1001;";
                chunkStr += "1,899,2,15,3,270,7,0,8,245,9,255,10,0,23,1;1,899,2,15,3,240,7,24,8,16,9,48,10,0,23,2;";
                chunkStr += "1,899,2,15,3,210,7,255,8,40,9,180,10,0,23,3;1,899,2,15,3,180,7,32,8,20,9,62,10,0,23,4;";
            }
        }

        // Spawn the exact segment around the player's current X position right now!
        chunkStr += buildSingleSegment(g_liveLastBuiltX, g_liveCurrentY, snapGrid(playerX), (g_liveStepCount % 2 == 0), g_liveStyle, g_liveStepCount);
        g_liveStepCount++;
        editor->createObjectsFromString(chunkStr, true, false);
    }
};

std::vector<BeatEvent> analyzeSongAudio(std::string const& songPath, float sensitivity) {
    std::vector<BeatEvent> beats;
    auto* engine = FMODAudioEngine::sharedEngine();
    if (!engine || !engine->m_system) return beats;

    FMOD::Sound* sound = nullptr;
    if (engine->m_system->createSound(songPath.c_str(), FMOD_OPENONLY | FMOD_ACCURATETIME, nullptr, &sound) != FMOD_OK || !sound) return beats;

    unsigned int lengthMs = 0;
    sound->getLength(&lengthMs, FMOD_TIMEUNIT_MS);
    float totalSec = std::min(lengthMs / 1000.0f, 180.0f);

    FMOD_SOUND_FORMAT format;
    int channels = 0, bits = 0;
    sound->getFormat(nullptr, &format, &channels, &bits);
    float sampleRate = 44100.0f;
    sound->getDefaults(&sampleRate, nullptr);

    unsigned int totalBytes = 0;
    sound->getLength(&totalBytes, FMOD_TIMEUNIT_PCMBYTES);

    int bytesPerSample = std::max((bits / 8) * std::max(channels, 1), 4);
    unsigned int chunkBytes = static_cast<unsigned int>(sampleRate * 0.035f) * bytesPerSample;
    std::vector<uint8_t> buffer(chunkBytes);
    float prevEnergy = 0.0f, lastBeatTime = -1.0f;
    float minGap = 0.32f + (1.0f - sensitivity) * 0.30f;

    for (unsigned int offset = 0; offset + chunkBytes < totalBytes; offset += chunkBytes) {
        float currentTime = static_cast<float>(offset) / (sampleRate * bytesPerSample);
        if (currentTime > totalSec) break;
        sound->seekData(offset / bytesPerSample);
        unsigned int readBytes = 0;
        if (sound->readData(buffer.data(), chunkBytes, &readBytes) != FMOD_OK || readBytes == 0) break;

        double sumSq = 0.0, lowPass = 0.0, bassSq = 0.0;
        int sampleCount = readBytes / 2;
        auto* pcm16 = reinterpret_cast<int16_t*>(buffer.data());
        for (int i = 0; i < sampleCount; ++i) {
            double norm = pcm16[i] / 32768.0;
            sumSq += norm * norm;
            lowPass = lowPass * 0.88 + norm * 0.12;
            bassSq += lowPass * lowPass;
        }
        float rms = sampleCount > 0 ? static_cast<float>(std::sqrt(sumSq / sampleCount)) : 0.0f;
        float bass = sampleCount > 0 ? static_cast<float>(std::sqrt(bassSq / sampleCount)) : 0.0f;

        if (rms > prevEnergy * 1.24f && rms > 0.055f && (currentTime - lastBeatTime) >= minGap) {
            bool strong = (bass > 0.22f || rms > prevEnergy * 1.45f);
            beats.push_back({ currentTime, rms, bass, strong });
            lastBeatTime = currentTime;
        }
        prevEnergy = prevEnergy * 0.72f + rms * 0.28f;
    }
    sound->release();
    return beats;
}
void buildArtStructure(std::string& str, float x1, float x2, float topY, DecoStyle style, int seed) {
    float startX = snapGrid(x1);
    float endX = std::max(startX, snapGrid(x2));
    float y = std::max(15.0f, snapGrid(topY));

    for (float x = startX; x <= endX; x += 30.0f) {
        bool isLeftEdge = (x <= startX + 1.0f);
        bool isRightEdge = (x >= endX - 1.0f);

        // 1. Solid playable surface block (ID 1) + crisp top border + inner glow line
        str += fmt::format("1,1,2,{},3,{},21,2,24,1;", x, y);
        str += fmt::format("1,503,2,{},3,{},21,1,24,3;", x, y + 14.0f);
        str += fmt::format("1,504,2,{},3,{},21,3,24,2;", x, y + 8.0f);

        // 2. Layered interior structure down to Y = 15
        for (float fillY = y - 30.0f; fillY >= 15.0f; fillY -= 30.0f) {
            str += fmt::format("1,1,2,{},3,{},21,2,24,1;", x, fillY);
            int gx = static_cast<int>((x - startX) / 30.0f);
            int gy = static_cast<int>((y - fillY) / 30.0f);
            if (!isLeftEdge && !isRightEdge && (gx % 2 == 1) && (gy % 2 == 1)) {
                str += fmt::format("1,211,2,{},3,{},21,3,24,2,32,0.5;", x, fillY);
                str += fmt::format("1,1700,2,{},3,{},21,1,24,3,32,0.45;", x, fillY);
            } else {
                str += fmt::format("1,468,2,{},3,{},21,2,24,2;", x, fillY);
            }
        }

        // 3. Side border trims & corner brackets
        if (isLeftEdge) {
            for (float ey = y; ey >= 15.0f; ey -= 30.0f)
                str += fmt::format("1,503,2,{},3,{},5,-90,21,1,24,3;", x - 14.0f, ey);
            if (y >= 45.0f) str += fmt::format("1,693,2,{},3,{},5,90,21,3,24,2,32,0.7;", x - 22.0f, y);
        }
        if (isRightEdge) {
            for (float ey = y; ey >= 15.0f; ey -= 30.0f)
                str += fmt::format("1,503,2,{},3,{},5,90,21,1,24,3;", x + 14.0f, ey);
            if (y >= 45.0f) str += fmt::format("1,693,2,{},3,{},5,180,21,3,24,2,32,0.7;", x + 22.0f, y);
        }

        // 4. Floating deco spires / lanterns above wide structures
        if (!isLeftEdge && !isRightEdge && (static_cast<int>(x / 30.0f) + seed) % 3 == 0) {
            str += fmt::format("1,1700,2,{},3,{},21,3,24,2,32,0.6;", x, y + 36.0f);
        }
    }

    // 5. Multi-layered Background Parallax Architecture (Z = -4 & Z = -5, Col 4)
    float midX = snapGrid((startX + endX) * 0.5f);
    if (seed % 3 == 0) {
        for (int tier = 0; tier < 4; ++tier) {
            str += fmt::format("1,693,2,{},3,{},21,4,24,-4,32,{};", midX, 60.0f + tier * 42.0f, 2.5f - tier * 0.4f);
        }
        str += fmt::format("1,1700,2,{},3,225,21,3,24,-3,32,0.8;", midX);
    } else if (seed % 3 == 1) {
        str += fmt::format("1,211,2,{},3,135,21,4,24,-5,32,2.8;", midX - 45.0f);
        str += fmt::format("1,211,2,{},3,165,21,4,24,-5,32,2.4;", midX + 45.0f);
        str += fmt::format("1,504,2,{},3,195,21,3,24,-4,32,2.2;", midX);
    } else {
        str += fmt::format("1,1700,2,{},3,180,21,4,24,-4,32,2.6;", midX);
        str += fmt::format("1,693,2,{},3,90,21,4,24,-5,32,2.2;", midX);
    }
}
// Builds a single click-synced obstacle segment centered on `clickX` with ZERO impossible ground walls!
std::string buildSingleSegment(float& prevEndX, float& currentY, float clickX, bool isStrong, DecoStyle style, int stepIdx) {
    std::string segStr;
    if (clickX <= prevEndX + 30.0f) return segStr;

    // Beat-synced Pulse Triggers at exact click X
    segStr += fmt::format("1,1006,2,{},3,330,7,255,8,255,9,255,45,0.03,46,0.05,47,0.25,51,3;", clickX);
    if (isStrong) {
        segStr += fmt::format("1,1006,2,{},3,300,7,55,8,60,9,85,45,0.02,46,0.04,47,0.22,51,1000;", clickX);
    }

    // Continuous safe runway up to `clickX` at `currentY` so the player NEVER drops onto bare ground into a wall!
    int pattern = stepIdx % 4;

    if (pattern == 0) {
        // PATTERN 0: Continuous solid platform + single spike right past `clickX` (player jumps at `clickX`!)
        float platEnd = clickX + 90.0f;
        buildArtStructure(segStr, prevEndX, platEnd, currentY, style, stepIdx);
        segStr += fmt::format("1,8,2,{},3,{},21,1,24,3;", clickX + 30.0f, currentY + 30.0f);
        prevEndX = platEnd;
    } else if (pattern == 1) {
        // PATTERN 1: Smooth +1 Block Step-Up (+30 units) right at `clickX`!
        // Runway goes all the way to `clickX`, then next platform starts at `clickX + 30` at `currentY + 30`!
        buildArtStructure(segStr, prevEndX, clickX, currentY, style, stepIdx);
        float nextY = std::min(currentY + 30.0f, 165.0f);
        float landEnd = clickX + 90.0f;
        buildArtStructure(segStr, clickX + 30.0f, landEnd, nextY, style, stepIdx + 1);
        currentY = nextY;
        prevEndX = landEnd;
    } else if (pattern == 2) {
        // PATTERN 2: Elevated Ledge + Click-Synced Orb at `clickX + 30`!
        // First ensure we are at least at `Y = 45` so the orb bridges cleanly across elevated platforms
        if (currentY < 45.0f) {
            buildArtStructure(segStr, prevEndX, clickX, 45.0f, style, stepIdx);
            currentY = 45.0f;
            prevEndX = clickX;
            return segStr;
        }
        buildArtStructure(segStr, prevEndX, clickX, currentY, style, stepIdx);
        int orbID = isStrong ? 36 : 141; // Yellow or Pink Orb
        float orbX = clickX + 60.0f;
        segStr += fmt::format("1,{},2,{},3,{},24,4;", orbID, orbX, currentY + 30.0f);
        float landStart = orbX + 60.0f;
        float landEnd = landStart + 90.0f;
        buildArtStructure(segStr, landStart, landEnd, currentY, style, stepIdx + 2);
        prevEndX = landEnd;
    } else {
        // PATTERN 3: Smooth Step-Down (-30 units) off `clickX`!
        buildArtStructure(segStr, prevEndX, clickX, currentY, style, stepIdx);
        float nextY = std::max(currentY - 30.0f, 15.0f);
        float landEnd = clickX + 120.0f;
        buildArtStructure(segStr, clickX + 60.0f, landEnd, nextY, style, stepIdx + 3);
        currentY = nextY;
        prevEndX = landEnd;
    }

    return segStr;
}

std::string buildFullAutoLayout(std::vector<BeatEvent> const& beats, DecoStyle style) {
    std::string levelStr;
    if (style == DecoStyle::AtmosphericArt) {
        levelStr += "1,899,2,15,3,330,7,18,8,20,9,28,10,0,23,1000;1,899,2,15,3,300,7,10,8,12,9,16,10,0,23,1001;";
        levelStr += "1,899,2,15,3,270,7,235,8,240,9,245,10,0,23,1;1,899,2,15,3,240,7,22,8,25,9,35,10,0,23,2;";
        levelStr += "1,899,2,15,3,210,7,255,8,210,9,120,10,0,23,3;1,899,2,15,3,180,7,32,8,36,9,48,10,0,23,4;";
    } else if (style == DecoStyle::ModernContrast) {
        levelStr += "1,899,2,15,3,330,7,15,8,22,9,42,10,0,23,1000;1,899,2,15,3,300,7,10,8,14,9,28,10,0,23,1001;";
        levelStr += "1,899,2,15,3,270,7,255,8,255,9,255,10,0,23,1;1,899,2,15,3,240,7,26,8,36,9,66,10,0,23,2;";
        levelStr += "1,899,2,15,3,210,7,255,8,85,9,115,10,0,23,3;1,899,2,15,3,180,7,22,8,32,9,58,10,0,23,4;";
    } else {
        levelStr += "1,899,2,15,3,330,7,16,8,10,9,32,10,0,23,1000;1,899,2,15,3,300,7,10,8,6,9,20,10,0,23,1001;";
        levelStr += "1,899,2,15,3,270,7,0,8,245,9,255,10,0,23,1;1,899,2,15,3,240,7,24,8,16,9,48,10,0,23,2;";
        levelStr += "1,899,2,15,3,210,7,255,8,40,9,180,10,0,23,3;1,899,2,15,3,180,7,32,8,20,9,62,10,0,23,4;";
    }

    const float speed1x = 311.58f;
    float prevEndX = 15.0f;
    float currentY = 15.0f; // Starts flush at Y = 15 (zero wall crash!)

    for (size_t i = 0; i < beats.size(); ++i) {
        float clickX = snapGrid(beats[i].timeSec * speed1x);
        if (clickX > prevEndX + 60.0f) {
            levelStr += buildSingleSegment(prevEndX, currentY, clickX, beats[i].isStrong, style, static_cast<int>(i));
        }
    }

    buildArtStructure(levelStr, prevEndX, prevEndX + 300.0f, currentY, style, 99);
    return levelStr;
}
class LayoutGenPopup : public geode::Popup {
protected:
    EditorUI* m_editorUI = nullptr;
    float m_density = 0.55f;
    CCLabelBMFont* m_styleLabel = nullptr;
    CCLabelBMFont* m_liveStatusLabel = nullptr;

    bool init(EditorUI* editorUI) {
        if (!Popup::init(370.f, 240.f)) return false;
        m_editorUI = editorUI;
        this->setTitle("Live Click-Sync & Art Gen");
        auto winSize = m_mainLayer->getContentSize();

        const char* names[3] = {
            "Style: Atmospheric Art (Warm Glow)",
            "Style: Modern Contrast (Coral/White)",
            "Style: Neon Overdrive (Cyan/Magenta)"
        };
        m_styleLabel = CCLabelBMFont::create(names[static_cast<int>(g_liveStyle)], "goldFont.fnt");
        m_styleLabel->setScale(0.55f);
        m_styleLabel->setPosition({ winSize.width / 2, winSize.height - 58.f });
        m_mainLayer->addChild(m_styleLabel);

        auto cycleStyleBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Switch Art Style", "goldFont.fnt", "GJ_button_04.png", 0.65f), this, menu_selector(LayoutGenPopup::onCycleStyle));
        cycleStyleBtn->setPosition({ winSize.width / 2, winSize.height - 88.f });

        m_liveStatusLabel = CCLabelBMFont::create(
            g_liveClickBuild ? "Live Click-Build: ON (Tap in Playtest!)" : "Live Click-Build: OFF",
            "bigFont.fnt"
        );
        m_liveStatusLabel->setScale(0.45f);
        m_liveStatusLabel->setPosition({ winSize.width / 2, winSize.height - 122.f });
        m_mainLayer->addChild(m_liveStatusLabel);

        auto liveToggleBtn = CCMenuItemSpriteExtra::create(
            ButtonSprite::create(g_liveClickBuild ? "Turn OFF Live Build" : "Enable Live Click-Build", "goldFont.fnt", "GJ_button_01.png", 0.68f),
            this, menu_selector(LayoutGenPopup::onToggleLive)
        );
        liveToggleBtn->setPosition({ winSize.width / 2 - 55.f, winSize.height - 156.f });

        auto resetPosBtn = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("Reset Pos", "goldFont.fnt", "GJ_button_05.png", 0.65f),
            this, menu_selector(LayoutGenPopup::onResetLive)
        );
        resetPosBtn->setPosition({ winSize.width / 2 + 105.f, winSize.height - 156.f });

        auto genAutoBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Auto-Build Whole Song", "goldFont.fnt", "GJ_button_02.png", 0.7f), this, menu_selector(LayoutGenPopup::onGenerateAuto));
        genAutoBtn->setPosition({ winSize.width / 2, 32.f });

        auto menu = CCMenu::create();
        menu->setPosition({ 0, 0 });
        menu->addChild(cycleStyleBtn);
        menu->addChild(liveToggleBtn);
        menu->addChild(resetPosBtn);
        menu->addChild(genAutoBtn);
        m_mainLayer->addChild(menu);
        return true;
    }

    void onCycleStyle(CCObject*) {
        int next = (static_cast<int>(g_liveStyle) + 1) % 3;
        g_liveStyle = static_cast<DecoStyle>(next);
        const char* names[3] = {
            "Style: Atmospheric Art (Warm Glow)",
            "Style: Modern Contrast (Coral/White)",
            "Style: Neon Overdrive (Cyan/Magenta)"
        };
        m_styleLabel->setString(names[next]);
    }

    void onToggleLive(CCObject*) {
        g_liveClickBuild = !g_liveClickBuild;
        if (g_liveClickBuild) {
            g_liveLastBuiltX = 15.0f;
            g_liveCurrentY = 15.0f;
            g_liveStepCount = 0;
            FLAlertLayer::create("Live Click-Build Active!", "Hit Playtest (Green Play button) and click to the beat! The level will generate in real time right up to where you click!", "Let's Go")->show();
        }
        this->onClose(nullptr);
    }

    void onResetLive(CCObject*) {
        g_liveLastBuiltX = 15.0f;
        g_liveCurrentY = 15.0f;
        g_liveStepCount = 0;
        m_liveStatusLabel->setString("Live Build Position Reset to Start!");
    }

    void onGenerateAuto(CCObject*) {
        if (!m_editorUI || !m_editorUI->m_editorLayer || !m_editorUI->m_editorLayer->m_level) return;
        std::string songPath = m_editorUI->m_editorLayer->m_level->getAudioFileName();
        if (songPath.empty()) {
            FLAlertLayer::create("No Song Found", "Select a song in Level Settings first!", "OK")->show();
            return;
        }
        auto beats = analyzeSongAudio(songPath, m_density);
        if (beats.empty()) {
            FLAlertLayer::create("Audio Error", "Could not read song audio. Make sure it is downloaded!", "OK")->show();
            return;
        }
        m_editorUI->m_editorLayer->createObjectsFromString(buildFullAutoLayout(beats, g_liveStyle), true, true);
        m_editorUI->updateButtons();
        FLAlertLayer::create("Auto-Level Built!", fmt::format("Built {} spawn-safe synced sections!", beats.size()).c_str(), "Playtest")->show();
        this->onClose(nullptr);
    }

public:
    static LayoutGenPopup* create(EditorUI* editorUI) {
        auto ret = new LayoutGenPopup();
        if (ret && ret->init(editorUI)) { ret->autorelease(); return ret; }
        CC_SAFE_DELETE(ret);
        return nullptr;
    }
};

class $modify(BeatGenEditorUI, EditorUI) {
    bool init(LevelEditorLayer* editorLayer) {
        if (!EditorUI::init(editorLayer)) return false;
        auto btn = CCMenuItemSpriteExtra::create(ButtonSprite::create("GEN", "goldFont.fnt", "GJ_button_01.png", 0.6f), this, menu_selector(BeatGenEditorUI::onOpenGenPopup));
        if (auto* menu = this->getChildByID("editor-buttons-menu")) { menu->addChild(btn); menu->updateLayout(); }
        return true;
    }
    void onOpenGenPopup(CCObject*) { LayoutGenPopup::create(this)->show(); }
};
