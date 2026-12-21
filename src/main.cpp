#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/LevelEditorLayer.hpp>
#include <Geode/ui/Popup.hpp>
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>
#include <random>

using namespace geode::prelude;

enum class DecoStyle { AtmosphericArt = 0, ModernContrast = 1, NeonOverdrive = 2 };
struct ClickPoint { float timeSec; float playerX; float playerY; };
struct BeatEvent { float timeSec; float energy; float bass; bool isStrong; };

static bool g_clickMapArmed = false;
static DecoStyle g_selectedStyle = DecoStyle::AtmosphericArt;
static std::vector<ClickPoint> g_recordedClicks;

float snapGrid(float val) {
    return std::round((val - 15.0f) / 30.0f) * 30.0f + 15.0f;
}

std::string buildMythicFromClicks(std::vector<ClickPoint> const& clicks, DecoStyle style);

class $modify(ClickTrackGameLayer, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
        if (!down || !isPlayer1 || !g_clickMapArmed || !this->m_player1) return;

        float t = static_cast<float>(this->m_gameState.m_levelTime);
        float px = this->m_player1->getPositionX();
        float py = this->m_player1->getPositionY();

        if (px > 180.0f && (g_recordedClicks.empty() || (t - g_recordedClicks.back().timeSec) > 0.14f)) {
            g_recordedClicks.push_back({ t, px, py });
        }
    }
};

class $modify(ClickBuildEditorLayer, LevelEditorLayer) {
    void onStopPlaytest() {
        LevelEditorLayer::onStopPlaytest();
        if (g_clickMapArmed && !g_recordedClicks.empty()) {
            g_clickMapArmed = false;
            std::string lvl = buildMythicFromClicks(g_recordedClicks, g_selectedStyle);
            this->createObjectsFromString(lvl, true, true);
            if (this->m_editorUI) this->m_editorUI->updateButtons();

            FLAlertLayer::create(
                "Mythic Layout Built!",
                fmt::format("Built {} click-synced obstacles right up to X = {}!", g_recordedClicks.size(), static_cast<int>(g_recordedClicks.back().playerX)).c_str(),
                "Playtest It!"
            )->show();
            g_recordedClicks.clear();
        }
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
    float minGap = 0.30f + (1.0f - sensitivity) * 0.30f;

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
// Clean, verified Mythic block structures (zero trigger icons on screen!)
void buildMythicStructure(std::string& str, float x1, float x2, float topY, DecoStyle style, int seed) {
    float startX = snapGrid(x1);
    float endX = std::max(startX, snapGrid(x2));
    float y = std::max(15.0f, snapGrid(topY));

    for (float x = startX; x <= endX; x += 30.0f) {
        bool isLeft = (x <= startX + 1.0f);
        bool isRight = (x >= endX - 1.0f);

        // 1. Solid playable top block (ID 1 = verified solid) + crisp top border + inner glow line
        str += fmt::format("1,1,2,{},3,{},21,2,24,1;", x, y);
        str += fmt::format("1,503,2,{},3,{},21,1,24,3;", x, y + 14.0f);
        str += fmt::format("1,504,2,{},3,{},21,3,24,2;", x, y + 7.0f);

        // 2. Clean dark architectural interior down to floor (Y = 15)
        for (float fillY = y - 30.0f; fillY >= 15.0f; fillY -= 30.0f) {
            str += fmt::format("1,1,2,{},3,{},21,2,24,1;", x, fillY);
            int gx = static_cast<int>((x - startX) / 30.0f);
            int gy = static_cast<int>((y - fillY) / 30.0f);
            if (!isLeft && !isRight && (gx % 2 == 1) && (gy % 2 == 1)) {
                // Pulsing inner core window (Col 3)
                str += fmt::format("1,211,2,{},3,{},21,3,24,2,32,0.48;", x, fillY);
            } else {
                // Clean brick/panel framing (ID 468)
                str += fmt::format("1,468,2,{},3,{},21,2,24,2;", x, fillY);
            }
        }

        // 3. Crisp left/right vertical borders & subtle 45-degree corner bevels
        if (isLeft) {
            for (float ey = y; ey >= 15.0f; ey -= 30.0f)
                str += fmt::format("1,503,2,{},3,{},5,-90,21,1,24,3;", x - 14.0f, ey);
        }
        if (isRight) {
            for (float ey = y; ey >= 15.0f; ey -= 30.0f)
                str += fmt::format("1,503,2,{},3,{},5,90,21,1,24,3;", x + 14.0f, ey);
        }
    }

    // 4. Layered Background Parallax Silhouettes (Z = -4 & -5, Col 4)
    float midX = snapGrid((startX + endX) * 0.5f);
    if (seed % 3 == 0) {
        for (int tier = 0; tier < 4; ++tier) {
            str += fmt::format("1,693,2,{},3,{},21,4,24,-4,32,{};", midX, 60.0f + tier * 42.0f, 2.4f - tier * 0.35f);
        }
    } else if (seed % 3 == 1) {
        str += fmt::format("1,211,2,{},3,135,21,4,24,-5,32,2.6;", midX - 45.0f);
        str += fmt::format("1,211,2,{},3,165,21,4,24,-5,32,2.2;", midX + 45.0f);
        str += fmt::format("1,504,2,{},3,195,21,3,24,-4,32,2.0;", midX);
    } else {
        str += fmt::format("1,693,2,{},3,90,21,4,24,-5,32,2.2;", midX);
    }
}

void appendColorSetup(std::string& levelStr, DecoStyle style) {
    // Placed high at Y = 630 so the 'P' trigger boxes stay completely out of your camera view!
    if (style == DecoStyle::AtmosphericArt) {
        levelStr += "1,899,2,15,3,630,7,18,8,20,9,28,10,0,23,1000;1,899,2,15,3,660,7,10,8,12,9,16,10,0,23,1001;";
        levelStr += "1,899,2,15,3,690,7,235,8,240,9,245,10,0,23,1;1,899,2,15,3,720,7,22,8,25,9,35,10,0,23,2;";
        levelStr += "1,899,2,15,3,750,7,255,8,210,9,120,10,0,23,3;1,899,2,15,3,780,7,32,8,36,9,48,10,0,23,4;";
    } else if (style == DecoStyle::ModernContrast) {
        levelStr += "1,899,2,15,3,630,7,15,8,22,9,42,10,0,23,1000;1,899,2,15,3,660,7,10,8,14,9,28,10,0,23,1001;";
        levelStr += "1,899,2,15,3,690,7,255,8,255,9,255,10,0,23,1;1,899,2,15,3,720,7,26,8,36,9,66,10,0,23,2;";
        levelStr += "1,899,2,15,3,750,7,255,8,85,9,115,10,0,23,3;1,899,2,15,3,780,7,22,8,32,9,58,10,0,23,4;";
    } else {
        levelStr += "1,899,2,15,3,630,7,16,8,10,9,32,10,0,23,1000;1,899,2,15,3,660,7,10,8,6,9,20,10,0,23,1001;";
        levelStr += "1,899,2,15,3,690,7,0,8,245,9,255,10,0,23,1;1,899,2,15,3,720,7,24,8,16,9,48,10,0,23,2;";
        levelStr += "1,899,2,15,3,750,7,255,8,40,9,180,10,0,23,3;1,899,2,15,3,780,7,32,8,20,9,62,10,0,23,4;";
    }
}
// Builds mythic gameplay from either User Clicks or Song Beats using your exact pacing rules!
std::string buildMythicFromClicks(std::vector<ClickPoint> const& clicks, DecoStyle style) {
    std::string levelStr;
    appendColorSetup(levelStr, style);

    // Spawn-safe open floor from X = 0 to X = 195 (ZERO blocks where you spawn!)
    float prevEndX = 195.0f;
    float currentY = 15.0f;
    float prevTime = 0.0f;
    std::mt19937 rng(101);

    for (size_t i = 0; i < clicks.size(); ++i) {
        float clickX = snapGrid(clicks[i].playerX);
        float dt = clicks[i].timeSec - prevTime;
        prevTime = clicks[i].timeSec;

        if (clickX <= prevEndX + 30.0f) continue;

        // Off-screen Pulse Trigger (Y = 630) synced to your exact click!
        levelStr += fmt::format("1,1006,2,{},3,630,7,255,8,255,9,255,45,0.03,46,0.05,47,0.25,51,3;", clickX);

        if (dt > 0.85f) {
            // LONG GAP BETWEEN CLICKS (> 0.85s): Slowly lower the ground in smooth 30-unit steps!
            float span = clickX - prevEndX;
            int steps = std::clamp(static_cast<int>(span / 120.0f), 2, 5);
            float stepW = snapGrid(span / steps) - 15.0f;
            stepW = std::max(60.0f, stepW);

            float cursorX = prevEndX;
            for (int s = 0; s < steps; ++s) {
                float nextCursorX = (s == steps - 1) ? clickX : (cursorX + stepW);
                buildMythicStructure(levelStr, cursorX, nextCursorX, currentY, style, static_cast<int>(i + s));
                currentY = std::max(15.0f, currentY - 30.0f); // Slowly lowers ground step by step!
                cursorX = nextCursorX + 30.0f;
            }
            // Place a spike at the end of the descent right where you clicked!
            float spikeRunEnd = clickX + 90.0f;
            buildMythicStructure(levelStr, clickX, spikeRunEnd, currentY, style, static_cast<int>(i + 9));
            levelStr += fmt::format("1,8,2,{},3,{},21,1,24,3;", clickX + 30.0f, currentY + 30.0f);
            prevEndX = spikeRunEnd;

        } else if (dt < 0.42f) {
            // QUICK CLICKS (< 0.42s): Flow chain of click-synced Orbs!
            // Keep at least Y = 45 so orbs float cleanly above ground
            if (currentY < 45.0f) {
                buildMythicStructure(levelStr, prevEndX, clickX - 60.0f, 45.0f, style, static_cast<int>(i));
                currentY = 45.0f;
            } else {
                buildMythicStructure(levelStr, prevEndX, clickX - 60.0f, currentY, style, static_cast<int>(i));
            }
            int orbID = (i % 2 == 0) ? 36 : 141; // Yellow & Pink flow orbs
            levelStr += fmt::format("1,{},2,{},3,{},24,4;", orbID, clickX, currentY + 45.0f);
            float landStart = clickX + 60.0f;
            float landEnd = landStart + 60.0f;
            buildMythicStructure(levelStr, landStart, landEnd, currentY, style, static_cast<int>(i + 1));
            prevEndX = landEnd;

        } else {
            // NORMAL CLICKS (0.42s - 0.85s): Either move ground UP (+30) OR place a Spike!
            bool moveUp = (rng() % 2 == 0) && (currentY < 195.0f);
            if (moveUp) {
                buildMythicStructure(levelStr, prevEndX, clickX, currentY, style, static_cast<int>(i));
                currentY += 30.0f; // Moves ground up 1 block!
                float nextRunEnd = clickX + 90.0f;
                buildMythicStructure(levelStr, clickX + 30.0f, nextRunEnd, currentY, style, static_cast<int>(i + 1));
                prevEndX = nextRunEnd;
            } else {
                float spikeRunEnd = clickX + 90.0f;
                buildMythicStructure(levelStr, prevEndX, spikeRunEnd, currentY, style, static_cast<int>(i));
                levelStr += fmt::format("1,8,2,{},3,{},21,1,24,3;", clickX + 30.0f, currentY + 30.0f);
                prevEndX = spikeRunEnd;
            }
        }
    }

    // Safe finish runway
    buildMythicStructure(levelStr, prevEndX, prevEndX + 240.0f, currentY, style, 99);
    return levelStr;
}
class LayoutGenPopup : public geode::Popup {
protected:
    EditorUI* m_editorUI = nullptr;
    float m_density = 0.55f;
    CCLabelBMFont* m_styleLabel = nullptr;
    CCLabelBMFont* m_armLabel = nullptr;

    bool init(EditorUI* editorUI) {
        if (!Popup::init(370.f, 235.f)) return false;
        m_editorUI = editorUI;
        this->setTitle("Mythic Click-Sync Generator");
        auto winSize = m_mainLayer->getContentSize();

        const char* names[3] = {
            "Style: Atmospheric Art (Warm Glow)",
            "Style: Modern Contrast (Coral/White)",
            "Style: Neon Overdrive (Cyan/Magenta)"
        };
        m_styleLabel = CCLabelBMFont::create(names[static_cast<int>(g_selectedStyle)], "goldFont.fnt");
        m_styleLabel->setScale(0.55f);
        m_styleLabel->setPosition({ winSize.width / 2, winSize.height - 58.f });
        m_mainLayer->addChild(m_styleLabel);

        auto cycleStyleBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Switch Art Style", "goldFont.fnt", "GJ_button_04.png", 0.65f), this, menu_selector(LayoutGenPopup::onCycleStyle));
        cycleStyleBtn->setPosition({ winSize.width / 2, winSize.height - 88.f });

        m_armLabel = CCLabelBMFont::create(
            g_clickMapArmed ? "Click-to-Map: ARMED (Hit Playtest!)" : "Click-to-Map: Ready",
            "bigFont.fnt"
        );
        m_armLabel->setScale(0.46f);
        m_armLabel->setPosition({ winSize.width / 2, winSize.height - 122.f });
        m_mainLayer->addChild(m_armLabel);

        auto armBtn = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("Arm Click-to-Map!", "goldFont.fnt", "GJ_button_01.png", 0.72f),
            this, menu_selector(LayoutGenPopup::onArmClickMap)
        );
        armBtn->setPosition({ winSize.width / 2, winSize.height - 156.f });

        auto genAutoBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Auto-Build From Song", "goldFont.fnt", "GJ_button_02.png", 0.68f), this, menu_selector(LayoutGenPopup::onGenerateAuto));
        genAutoBtn->setPosition({ winSize.width / 2, 30.f });

        auto menu = CCMenu::create();
        menu->setPosition({ 0, 0 });
        menu->addChild(cycleStyleBtn);
        menu->addChild(armBtn);
        menu->addChild(genAutoBtn);
        m_mainLayer->addChild(menu);
        return true;
    }

    void onCycleStyle(CCObject*) {
        int next = (static_cast<int>(g_selectedStyle) + 1) % 3;
        g_selectedStyle = static_cast<DecoStyle>(next);
        const char* names[3] = {
            "Style: Atmospheric Art (Warm Glow)",
            "Style: Modern Contrast (Coral/White)",
            "Style: Neon Overdrive (Cyan/Magenta)"
        };
        m_styleLabel->setString(names[next]);
    }

    void onArmClickMap(CCObject*) {
        g_recordedClicks.clear();
        g_clickMapArmed = true;
        FLAlertLayer::create(
            "Click-to-Map Armed!",
            "1. Hit Playtest (Green Play button).\n2. Tap to the beat as far as you want!\n3. Hit Stop Playtest—your mythic level will instantly generate up to where you reached!",
            "Got It"
        )->show();
        this->onClose(nullptr);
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
        std::vector<ClickPoint> syntheticClicks;
        for (auto const& b : beats) {
            syntheticClicks.push_back({ b.timeSec, b.timeSec * 311.58f, 15.0f });
        }
        m_editorUI->m_editorLayer->createObjectsFromString(buildMythicFromClicks(syntheticClicks, g_selectedStyle), true, true);
        m_editorUI->updateButtons();
        FLAlertLayer::create("Auto-Level Built!", fmt::format("Built {} mythic synced sections!", syntheticClicks.size()).c_str(), "Playtest")->show();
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
