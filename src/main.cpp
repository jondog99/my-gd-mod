#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/ui/Popup.hpp>
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>
#include <random>

using namespace geode::prelude;

enum class DecoStyle { AtmosphericArt = 0, ModernContrast = 1, NeonOverdrive = 2 };
struct BeatEvent { float timeSec; float energy; float bass; bool isStrong; };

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
    float minGap = 0.28f + (1.0f - sensitivity) * 0.30f;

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

float snapGrid(float val) {
    return std::round((val - 15.0f) / 30.0f) * 30.0f + 15.0f;
}
void buildArtStructure(std::string& str, float x1, float x2, float topY, DecoStyle style, int seed) {
    float startX = snapGrid(x1);
    float endX = std::max(startX + 30.0f, snapGrid(x2));
    float y = snapGrid(topY);

    for (float x = startX; x <= endX; x += 30.0f) {
        bool isLeftEdge = (x <= startX + 1.0f);
        bool isRightEdge = (x >= endX - 1.0f);

        str += fmt::format("1,1,2,{},3,{},21,2,24,1;", x, y);
        str += fmt::format("1,503,2,{},3,{},21,1,24,3;", x, y + 14.0f);

        for (float fillY = y - 30.0f; fillY >= 15.0f; fillY -= 30.0f) {
            str += fmt::format("1,1,2,{},3,{},21,2,24,1;", x, fillY);
            int gridX = static_cast<int>((x - startX) / 30.0f);
            int gridY = static_cast<int>((y - fillY) / 30.0f);
            if (!isLeftEdge && !isRightEdge && (gridX % 2 == 1) && (gridY == 1 || gridY == 2)) {
                str += fmt::format("1,211,2,{},3,{},21,3,24,2,32,0.55;", x, fillY);
            } else {
                str += fmt::format("1,468,2,{},3,{},21,2,24,2;", x, fillY);
            }
        }

        if (isLeftEdge) {
            for (float edgeY = y; edgeY >= 15.0f; edgeY -= 30.0f)
                str += fmt::format("1,503,2,{},3,{},5,-90,21,1,24,3;", x - 14.0f, edgeY);
        }
        if (isRightEdge) {
            for (float edgeY = y; edgeY >= 15.0f; edgeY -= 30.0f)
                str += fmt::format("1,503,2,{},3,{},5,90,21,1,24,3;", x + 14.0f, edgeY);
        }
        if (y >= 105.0f && (static_cast<int>(x / 30.0f) + seed) % 2 == 0) {
            str += fmt::format("1,505,2,{},3,{},5,180,21,3,24,2;", x, y - 16.0f);
        }
    }

    float midX = snapGrid((startX + endX) * 0.5f);
    if (seed % 2 == 0) {
        for (int tier = 0; tier < 3; ++tier) {
            str += fmt::format("1,693,2,{},3,{},21,4,24,-4,32,{};", midX, 75.0f + tier * 45.0f, 2.2f - tier * 0.45f);
        }
    } else {
        str += fmt::format("1,211,2,{},3,135,21,4,24,-4,32,2.6;", midX);
        str += fmt::format("1,693,2,{},3,195,21,4,24,-4,32,1.8;", midX);
    }
}
std::string buildLayoutString(std::vector<BeatEvent> const& beats, DecoStyle style) {
    std::string levelStr;

    if (style == DecoStyle::AtmosphericArt) {
        levelStr += "1,899,2,15,3,330,7,18,8,20,9,26,10,0,23,1000;1,899,2,15,3,300,7,10,8,11,9,15,10,0,23,1001;";
        levelStr += "1,899,2,15,3,270,7,235,8,235,9,240,10,0,23,1;1,899,2,15,3,240,7,24,8,26,9,34,10,0,23,2;";
        levelStr += "1,899,2,15,3,210,7,255,8,215,9,130,10,0,23,3;1,899,2,15,3,180,7,32,8,35,9,45,10,0,23,4;";
    } else if (style == DecoStyle::ModernContrast) {
        levelStr += "1,899,2,15,3,330,7,15,8,22,9,42,10,0,23,1000;1,899,2,15,3,300,7,10,8,14,9,28,10,0,23,1001;";
        levelStr += "1,899,2,15,3,270,7,255,8,255,9,255,10,0,23,1;1,899,2,15,3,240,7,28,8,38,9,68,10,0,23,2;";
        levelStr += "1,899,2,15,3,210,7,255,8,85,9,115,10,0,23,3;1,899,2,15,3,180,7,22,8,32,9,58,10,0,23,4;";
    } else {
        levelStr += "1,899,2,15,3,330,7,16,8,10,9,32,10,0,23,1000;1,899,2,15,3,300,7,10,8,6,9,20,10,0,23,1001;";
        levelStr += "1,899,2,15,3,270,7,0,8,245,9,255,10,0,23,1;1,899,2,15,3,240,7,24,8,16,9,48,10,0,23,2;";
        levelStr += "1,899,2,15,3,210,7,255,8,40,9,180,10,0,23,3;1,899,2,15,3,180,7,32,8,20,9,62,10,0,23,4;";
    }

    const float speedTable[4] = { 251.16f, 311.58f, 387.42f, 468.00f };
    const int speedPortalIDs[4] = { 200, 201, 202, 203 };
    int currentSpeedIdx = 1, lastPortalIdx = -1, gamemode = 0, lastPattern = -1;
    float currentX = 345.0f, lastTime = 0.0f, currentY = 75.0f;
    std::mt19937 rng(42);

    buildArtStructure(levelStr, 45.0f, 345.0f, 75.0f, style, 0);

    for (size_t i = 0; i < beats.size(); ++i) {
        float dt = std::clamp(beats[i].timeSec - lastTime, 0.32f, 0.95f);
        float stepDist = std::clamp(snapGrid(dt * speedTable[currentSpeedIdx]) - 15.0f, 120.0f, 240.0f);
        float nextX = currentX + stepDist;
        lastTime = beats[i].timeSec;

        levelStr += fmt::format("1,1006,2,{},3,330,7,255,8,255,9,255,45,0.03,46,0.05,47,0.25,51,3;", currentX);
        if (beats[i].isStrong) {
            levelStr += fmt::format("1,1006,2,{},3,300,7,55,8,60,9,85,45,0.02,46,0.04,47,0.22,51,1000;", currentX);
        }

        if (i % 12 == 0 && i > 0) {
            int targetSpeed = (beats[i].energy > 0.36f) ? 2 : (beats[i].energy < 0.12f ? 0 : 1);
            if (targetSpeed != lastPortalIdx) {
                levelStr += fmt::format("1,{},2,{},3,{},24,4;", speedPortalIDs[targetSpeed], currentX, currentY + 45.0f);
                currentSpeedIdx = lastPortalIdx = targetSpeed;
            }
            gamemode = (beats[i].bass > 0.26f) ? 1 : (beats[i].energy > 0.30f ? 2 : 0);
            int portalID = (gamemode == 1) ? 47 : (gamemode == 2 ? 13 : 12);
            levelStr += fmt::format("1,{},2,{},3,{},24,4;", portalID, currentX + 30.0f, currentY + 45.0f);
            currentY = 75.0f;
        }

        if (gamemode == 2) {
            float targetY = 75.0f + ((i % 4 == 0) ? 30.0f : (i % 4 == 2 ? 60.0f : 30.0f));
            buildArtStructure(levelStr, currentX, nextX, targetY, style, static_cast<int>(i));
            float ceilY = targetY + 180.0f;
            for (float cx = currentX; cx <= nextX; cx += 30.0f) {
                levelStr += fmt::format("1,1,2,{},3,{},21,2,24,1;1,503,2,{},3,{},5,180,21,1,24,3;", snapGrid(cx), snapGrid(ceilY), snapGrid(cx), snapGrid(ceilY) - 14.0f);
            }
            if (beats[i].isStrong) levelStr += fmt::format("1,36,2,{},3,{},24,4;", snapGrid(currentX + stepDist * 0.5f), snapGrid(targetY + 90.0f));
            currentY = targetY;
        } else if (gamemode == 1) {
            float floorY = 75.0f, ceilY = 225.0f;
            buildArtStructure(levelStr, currentX, nextX, floorY, style, static_cast<int>(i));
            for (float cx = currentX; cx <= nextX; cx += 30.0f) {
                levelStr += fmt::format("1,1,2,{},3,{},21,2,24,1;1,503,2,{},3,{},5,180,21,1,24,3;", snapGrid(cx), ceilY, snapGrid(cx), ceilY - 14.0f);
            }
            if (i % 2 == 0) levelStr += fmt::format("1,8,2,{},3,{},21,1,24,3;", snapGrid(nextX - 30.0f), floorY + 30.0f);
            else levelStr += fmt::format("1,8,2,{},3,{},5,180,21,1,24,3;", snapGrid(nextX - 30.0f), ceilY - 30.0f);
            currentY = floorY;
        } else {
            int pattern = rng() % 5;
            if (pattern == lastPattern) pattern = (pattern + 1) % 5;
            lastPattern = pattern;

            if (pattern == 0) {
                buildArtStructure(levelStr, currentX, nextX, currentY, style, static_cast<int>(i));
                levelStr += fmt::format("1,8,2,{},3,{},21,1,24,3;", snapGrid(currentX + stepDist * 0.5f), currentY + 30.0f);
            } else if (pattern == 1) {
                float midX = snapGrid(currentX + stepDist * 0.45f);
                buildArtStructure(levelStr, currentX, midX, currentY, style, static_cast<int>(i));
                float nextY = std::min(currentY + 30.0f, 195.0f);
                buildArtStructure(levelStr, midX + 30.0f, nextX, nextY, style, static_cast<int>(i + 1));
                currentY = nextY;
            } else if (pattern == 2) {
                float launchEnd = snapGrid(currentX + 60.0f);
                buildArtStructure(levelStr, currentX, launchEnd, currentY, style, static_cast<int>(i));
                int orbID = beats[i].isStrong ? 36 : 141;
                float orbX = snapGrid(launchEnd + 60.0f);
                levelStr += fmt::format("1,{},2,{},3,{},24,4;", orbID, orbX, currentY + 30.0f);
                float landStart = snapGrid(orbX + 60.0f);
                nextX = std::max(nextX, landStart + 60.0f);
                buildArtStructure(levelStr, landStart, nextX, currentY, style, static_cast<int>(i + 2));
            } else if (pattern == 3) {
                float padX = snapGrid(currentX + 60.0f);
                buildArtStructure(levelStr, currentX, padX, currentY, style, static_cast<int>(i));
                levelStr += fmt::format("1,35,2,{},3,{},24,4;", padX, currentY + 18.0f);
                float highY = std::min(currentY + 60.0f, 225.0f);
                float landStart = snapGrid(padX + 90.0f);
                nextX = std::max(nextX, landStart + 60.0f);
                buildArtStructure(levelStr, landStart, nextX, highY, style, static_cast<int>(i + 3));
                currentY = highY;
            } else {
                float dropEnd = snapGrid(currentX + 60.0f);
                buildArtStructure(levelStr, currentX, dropEnd, currentY, style, static_cast<int>(i));
                float lowY = std::max(currentY - 60.0f, 75.0f);
                float landStart = snapGrid(dropEnd + 90.0f);
                nextX = std::max(nextX, landStart + 60.0f);
                buildArtStructure(levelStr, landStart, nextX, lowY, style, static_cast<int>(i + 4));
                currentY = lowY;
            }
        }
        currentX = nextX;
    }

    buildArtStructure(levelStr, currentX, currentX + 300.0f, currentY, style, 99);
    return levelStr;
}
class LayoutGenPopup : public geode::Popup {
protected:
    EditorUI* m_editorUI = nullptr;
    DecoStyle m_selectedStyle = DecoStyle::AtmosphericArt;
    float m_density = 0.55f;
    CCLabelBMFont* m_styleLabel = nullptr;
    CCLabelBMFont* m_densityLabel = nullptr;

    bool init(EditorUI* editorUI) {
        if (!Popup::init(360.f, 230.f)) return false;
        m_editorUI = editorUI;
        this->setTitle("Beat Layout & Art Generator");
        auto winSize = m_mainLayer->getContentSize();

        m_styleLabel = CCLabelBMFont::create("Style: Atmospheric Art (Warm Glow)", "goldFont.fnt");
        m_styleLabel->setScale(0.55f);
        m_styleLabel->setPosition({ winSize.width / 2, winSize.height - 65.f });
        m_mainLayer->addChild(m_styleLabel);

        auto cycleStyleBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Switch Art Style", "goldFont.fnt", "GJ_button_04.png", 0.7f), this, menu_selector(LayoutGenPopup::onCycleStyle));
        cycleStyleBtn->setPosition({ winSize.width / 2, winSize.height - 98.f });

        m_densityLabel = CCLabelBMFont::create("Gameplay: Balanced Sync", "bigFont.fnt");
        m_densityLabel->setScale(0.5f);
        m_densityLabel->setPosition({ winSize.width / 2, winSize.height - 134.f });
        m_mainLayer->addChild(m_densityLabel);

        auto cycleDensBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Switch Pacing", "goldFont.fnt", "GJ_button_05.png", 0.7f), this, menu_selector(LayoutGenPopup::onCycleDensity));
        cycleDensBtn->setPosition({ winSize.width / 2, winSize.height - 165.f });

        auto genBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Generate Level!", "goldFont.fnt", "GJ_button_01.png", 0.85f), this, menu_selector(LayoutGenPopup::onGenerate));
        genBtn->setPosition({ winSize.width / 2, 32.f });

        auto menu = CCMenu::create();
        menu->setPosition({ 0, 0 });
        menu->addChild(cycleStyleBtn);
        menu->addChild(cycleDensBtn);
        menu->addChild(genBtn);
        m_mainLayer->addChild(menu);
        return true;
    }

    void onCycleStyle(CCObject*) {
        int next = (static_cast<int>(m_selectedStyle) + 1) % 3;
        m_selectedStyle = static_cast<DecoStyle>(next);
        const char* names[3] = {
            "Style: Atmospheric Art (Warm Glow)",
            "Style: Modern Contrast (Coral/White)",
            "Style: Neon Overdrive (Cyan/Magenta)"
        };
        m_styleLabel->setString(names[next]);
    }

    void onCycleDensity(CCObject*) {
        if (m_density < 0.4f) { m_density = 0.55f; m_densityLabel->setString("Gameplay: Balanced Sync"); }
        else if (m_density < 0.8f) { m_density = 0.85f; m_densityLabel->setString("Gameplay: Fast / Intense Sync"); }
        else { m_density = 0.25f; m_densityLabel->setString("Gameplay: Chill / Flow Sync"); }
    }

    void onGenerate(CCObject*) {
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
        m_editorUI->m_editorLayer->createObjectsFromString(buildLayoutString(beats, m_selectedStyle), true, true);
        m_editorUI->updateButtons();
        FLAlertLayer::create("Level Generated!", fmt::format("Built {} synced sections with solid blocks, BG silhouettes & beat pulses!", beats.size()).c_str(), "Playtest")->show();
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
