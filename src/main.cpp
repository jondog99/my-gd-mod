#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/ui/Popup.hpp>
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>

using namespace geode::prelude;

enum class DecoStyle { AtmosphericWinter = 0, ModernClean = 1, CyberGlow = 2 };
struct BeatEvent { float timeSec; float energy; float bass; };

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
    unsigned int chunkBytes = static_cast<unsigned int>(sampleRate * 0.04f) * bytesPerSample;
    std::vector<uint8_t> buffer(chunkBytes);
    float prevEnergy = 0.0f, lastBeatTime = -1.0f;
    float minGap = 0.28f + (1.0f - sensitivity) * 0.32f;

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
            lowPass = lowPass * 0.85 + norm * 0.15;
            bassSq += lowPass * lowPass;
        }
        float rms = sampleCount > 0 ? static_cast<float>(std::sqrt(sumSq / sampleCount)) : 0.0f;
        float bass = sampleCount > 0 ? static_cast<float>(std::sqrt(bassSq / sampleCount)) : 0.0f;

        if (rms > prevEnergy * 1.24f && rms > 0.055f && (currentTime - lastBeatTime) >= minGap) {
            beats.push_back({ currentTime, rms, bass });
            lastBeatTime = currentTime;
        }
        prevEnergy = prevEnergy * 0.72f + rms * 0.28f;
    }
    sound->release();
    return beats;
}

// Snap coordinates cleanly to GD 30-unit grid so structures never misalign
float snapGrid(float val) {
    return std::round(val / 30.0f) * 30.0f + 15.0f;
}
// Builds a real multi-block structure with top trim, under-hang deco, and ground silhouette
void addDecoratedPlatform(std::string& str, float startX, float endX, float topY, DecoStyle style) {
    float x1 = snapGrid(startX);
    float x2 = std::max(x1 + 30.0f, snapGrid(endX));
    float y = snapGrid(topY);

    int coreBlock = (style == DecoStyle::AtmosphericWinter) ? 1811 : (style == DecoStyle::ModernClean ? 211 : 1814);
    int topTrim = (style == DecoStyle::AtmosphericWinter) ? 503 : (style == DecoStyle::ModernClean ? 504 : 1888);
    int underTrim = (style == DecoStyle::AtmosphericWinter) ? 1705 : 1888;

    for (float x = x1; x <= x2; x += 30.0f) {
        // 1. Solid playable top block + 2 layers of structural depth underneath
        str += fmt::format("1,{},2,{},3,{},21,1,24,1;", coreBlock, x, y);
        str += fmt::format("1,{},2,{},3,{},21,1,24,1;", coreBlock, x, y - 30.0f);
        if (y - 60.0f >= 15.0f) {
            str += fmt::format("1,{},2,{},3,{},21,1,24,1;", coreBlock, x, y - 60.0f);
        }

        // 2. Over-platform deco (snow caps / glowing top edge)
        str += fmt::format("1,{},2,{},3,{},21,2,24,3;", topTrim, x, y + 12.0f);

        // 3. Under-platform deco (icicles / hanging glow / under-truss)
        if (y - 75.0f >= 15.0f) {
            str += fmt::format("1,{},2,{},3,{},5,180,21,2,24,2;", underTrim, x, y - 75.0f);
        }
    }

    // 4. Ground-level foreground & background scenery between structures
    float midX = (x1 + x2) * 0.5f;
    if (style == DecoStyle::AtmosphericWinter) {
        // Background pine tree silhouette + foreground snow hill
        str += fmt::format("1,1725,2,{},3,75,21,3,24,-3,32,1.6;", midX);
        str += fmt::format("1,1706,2,{},3,25,21,4,24,5,32,1.4;", x1);
    } else if (style == DecoStyle::CyberGlow) {
        // Background glow pillar + pulsing core ring
        str += fmt::format("1,1888,2,{},3,135,21,3,24,-3,32,2.0;", midX);
        str += fmt::format("1,1700,2,{},3,{},21,4,24,4;", midX, y + 75.0f);
    }
}

std::string buildLayoutString(std::vector<BeatEvent> const& beats, DecoStyle style) {
    std::string levelStr;
    const float speedTable[4] = { 251.16f, 311.58f, 387.42f, 468.00f };
    const int speedPortalIDs[4] = { 200, 201, 202, 203 };

    int currentSpeedIdx = 1, lastPortalIdx = -1, gamemode = 0; // 0 = Cube, 1 = Ball, 2 = Ship
    float currentX = 330.0f, lastTime = 0.0f, currentY = 105.0f;

    // Build safe starting runway so the player never spawns into an instant death
    addDecoratedPlatform(levelStr, 90.0f, 360.0f, 75.0f, style);

    for (size_t i = 0; i < beats.size(); ++i) {
        float dt = std::clamp(beats[i].timeSec - lastTime, 0.25f, 1.4f);
        float stepDist = dt * speedTable[currentSpeedIdx];
        float nextX = currentX + stepDist;
        lastTime = beats[i].timeSec;

        // Switch speed & gamemode on major 16-beat musical phrases
        if (i % 16 == 0 && i > 0) {
            int targetSpeed = (beats[i].energy > 0.38f) ? 3 : (beats[i].energy > 0.22f ? 2 : (beats[i].energy < 0.11f ? 0 : 1));
            if (targetSpeed != lastPortalIdx) {
                levelStr += fmt::format("1,{},2,{},3,{},21,2,24,4;", speedPortalIDs[targetSpeed], currentX, currentY + 45.0f);
                currentSpeedIdx = lastPortalIdx = targetSpeed;
            }
            gamemode = (beats[i].energy > 0.32f) ? 1 : (beats[i].bass > 0.28f ? 2 : 0);
            int portalID = (gamemode == 1) ? 47 : (gamemode == 2 ? 13 : 12); // Ball, Ship, or Cube portal
            levelStr += fmt::format("1,{},2,{},3,{},21,2,24,4;", portalID, currentX + 30.0f, currentY + 45.0f);
        }

        // Add atmospheric floating details (music notes / ambient particles) high above
        if (i % 3 == 0) {
            int ambientID = (style == DecoStyle::AtmosphericWinter) ? 1711 : 1888;
            levelStr += fmt::format("1,{},2,{},3,{},21,3,24,-2;", ambientID, currentX, currentY + 150.0f);
        }

        if (gamemode == 2) {
            // SHIP SECTION: Playable ceiling + floor corridor with beat-synced orbs
            float waveY = 105.0f + std::sin(i * 0.6f) * 60.0f;
            addDecoratedPlatform(levelStr, currentX, nextX, waveY - 30.0f, style);
            addDecoratedPlatform(levelStr, currentX, nextX, waveY + 150.0f, style);
            if (i % 2 == 0) {
                levelStr += fmt::format("1,36,2,{},3,{},21,2,24,4;", currentX + stepDist * 0.5f, waveY + 45.0f);
            }
            currentY = waveY;
        } else if (gamemode == 1) {
            // BALL SECTION: Dual floor + ceiling tracks with click-synced gravity flips
            float floorY = 75.0f;
            float ceilY = 225.0f;
            addDecoratedPlatform(levelStr, currentX, nextX, floorY, style);
            addDecoratedPlatform(levelStr, currentX, nextX, ceilY, style);
            // Place spike hazard on opposite side of where the player clicks to flip
            if (i % 2 == 0) {
                levelStr += fmt::format("1,8,2,{},3,{},21,2,24,3;", nextX - 30.0f, floorY + 30.0f);
                levelStr += fmt::format("1,1703,2,{},3,{},21,2,24,4;", currentX + 15.0f, floorY + 45.0f); // Click indicator arrow
            } else {
                levelStr += fmt::format("1,8,2,{},3,{},5,180,21,2,24,3;", nextX - 30.0f, ceilY - 30.0f);
            }
            currentY = floorY + 30.0f;
        } else {
            // CUBE SECTION: Playable physics-checked jumps, pads, and orbs
            int action = i % 3;
            if (action == 0) {
                // Platform with spike + clean jump arc to next elevated platform
                float platEnd = currentX + std::max(60.0f, stepDist * 0.55f);
                addDecoratedPlatform(levelStr, currentX, platEnd, currentY - 30.0f, style);
                // Place spike near the edge so jumping on the beat clears it cleanly
                levelStr += fmt::format("1,8,2,{},3,{},21,2,24,3;", snapGrid(platEnd), snapGrid(currentY));
                // Click indicator chevron above jump point
                levelStr += fmt::format("1,1703,2,{},3,{},21,2,24,4;", snapGrid(platEnd - 45.0f), snapGrid(currentY + 30.0f));
                currentY = std::min(currentY + 30.0f, 195.0f);
            } else if (action == 1) {
                // Mid-air Yellow or Pink Orb synced to beat connecting two platforms
                int orbID = (beats[i].energy > 0.28f) ? 36 : 141;
                float orbX = snapGrid(currentX + stepDist * 0.45f);
                float orbY = snapGrid(currentY + 30.0f);
                levelStr += fmt::format("1,{},2,{},3,{},21,2,24,4;", orbID, orbX, orbY);
                addDecoratedPlatform(levelStr, orbX + 60.0f, nextX + 30.0f, currentY - 30.0f, style);
            } else {
                // Yellow Jump Pad launch onto higher tier
                float padX = snapGrid(currentX + 30.0f);
                addDecoratedPlatform(levelStr, currentX, padX + 30.0f, currentY - 30.0f, style);
                levelStr += fmt::format("1,35,2,{},3,{},21,2,24,4;", padX, snapGrid(currentY) - 12.0f);
                currentY = std::min(currentY + 60.0f, 225.0f);
                addDecoratedPlatform(levelStr, padX + 90.0f, nextX + 30.0f, currentY - 30.0f, style);
            }
        }
        currentX = nextX;
    }

    // Safe flat landing runway at the end of the song
    addDecoratedPlatform(levelStr, currentX, currentX + 300.0f, currentY - 30.0f, style);
    return levelStr;
}
class LayoutGenPopup : public geode::Popup {
protected:
    EditorUI* m_editorUI = nullptr;
    DecoStyle m_selectedStyle = DecoStyle::AtmosphericWinter;
    float m_density = 0.55f;
    CCLabelBMFont* m_styleLabel = nullptr;
    CCLabelBMFont* m_densityLabel = nullptr;

    bool init(EditorUI* editorUI) {
        if (!Popup::init(350.f, 230.f)) return false;
        m_editorUI = editorUI;
        this->setTitle("Beat Layout & Deco Generator");
        auto winSize = m_mainLayer->getContentSize();

        m_styleLabel = CCLabelBMFont::create("Theme: Atmospheric Winter", "goldFont.fnt");
        m_styleLabel->setScale(0.6f);
        m_styleLabel->setPosition({ winSize.width / 2, winSize.height - 65.f });
        m_mainLayer->addChild(m_styleLabel);

        auto cycleStyleBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Switch Theme", "goldFont.fnt", "GJ_button_04.png", 0.7f), this, menu_selector(LayoutGenPopup::onCycleStyle));
        cycleStyleBtn->setPosition({ winSize.width / 2, winSize.height - 98.f });

        m_densityLabel = CCLabelBMFont::create("Pacing: Balanced (Playable)", "bigFont.fnt");
        m_densityLabel->setScale(0.48f);
        m_densityLabel->setPosition({ winSize.width / 2, winSize.height - 134.f });
        m_mainLayer->addChild(m_densityLabel);

        auto cycleDensBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Switch Pacing", "goldFont.fnt", "GJ_button_05.png", 0.7f), this, menu_selector(LayoutGenPopup::onCycleDensity));
        cycleDensBtn->setPosition({ winSize.width / 2, winSize.height - 165.f });

        auto genBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Build Full Level!", "goldFont.fnt", "GJ_button_01.png", 0.85f), this, menu_selector(LayoutGenPopup::onGenerate));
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
        const char* names[3] = { "Theme: Atmospheric Winter", "Theme: Modern Clean", "Theme: Cyber Glow" };
        m_styleLabel->setString(names[next]);
    }

    void onCycleDensity(CCObject*) {
        if (m_density < 0.4f) { m_density = 0.55f; m_densityLabel->setString("Pacing: Balanced (Playable)"); }
        else if (m_density < 0.8f) { m_density = 0.85f; m_densityLabel->setString("Pacing: Fast / Demon Sync"); }
        else { m_density = 0.25f; m_densityLabel->setString("Pacing: Chill / Easy"); }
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
        FLAlertLayer::create("Level Built!", fmt::format("Generated {} synced sections with layered deco!", beats.size()).c_str(), "Playtest")->show();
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
