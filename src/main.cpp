#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/ui/Popup.hpp>
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>

using namespace geode::prelude;

enum class DecoStyle { Classic = 0, Modern = 1, CyberGlow = 2 };
struct BeatEvent { float timeSec; float energy; };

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
    unsigned int chunkBytes = static_cast<unsigned int>(sampleRate * 0.05f) * bytesPerSample;
    std::vector<uint8_t> buffer(chunkBytes);
    float prevEnergy = 0.0f, lastBeatTime = -1.0f;
    float minGap = 0.22f + (1.0f - sensitivity) * 0.35f;

    for (unsigned int offset = 0; offset + chunkBytes < totalBytes; offset += chunkBytes) {
        float currentTime = static_cast<float>(offset) / (sampleRate * bytesPerSample);
        if (currentTime > totalSec) break;
        sound->seekData(offset / bytesPerSample);
        unsigned int readBytes = 0;
        if (sound->readData(buffer.data(), chunkBytes, &readBytes) != FMOD_OK || readBytes == 0) break;

        double sumSq = 0.0;
        int sampleCount = readBytes / 2;
        auto* pcm16 = reinterpret_cast<int16_t*>(buffer.data());
        for (int i = 0; i < sampleCount; ++i) {
            double norm = pcm16[i] / 32768.0;
            sumSq += norm * norm;
        }
        float rms = sampleCount > 0 ? static_cast<float>(std::sqrt(sumSq / sampleCount)) : 0.0f;

        if (rms > prevEnergy * 1.28f && rms > 0.06f && (currentTime - lastBeatTime) >= minGap) {
            beats.push_back({ currentTime, rms });
            lastBeatTime = currentTime;
        }
        prevEnergy = prevEnergy * 0.7f + rms * 0.3f;
    }
    sound->release();
    return beats;
}

std::string buildLayoutString(std::vector<BeatEvent> const& beats, DecoStyle style) {
    std::string levelStr;
    const float speedTable[4] = { 251.16f, 311.58f, 387.42f, 468.00f };
    const int speedPortalIDs[4] = { 200, 201, 202, 203 };
    int currentSpeedIdx = 1, lastPortalIdx = -1;
    float currentX = 300.0f, lastTime = 0.0f, currentY = 105.0f;
    int blockID = (style == DecoStyle::Classic) ? 1 : (style == DecoStyle::Modern ? 211 : 1811);
    int spikeID = (style == DecoStyle::Classic) ? 8 : (style == DecoStyle::Modern ? 39 : 1715);

    for (size_t i = 0; i < beats.size(); ++i) {
        currentX += (beats[i].timeSec - lastTime) * speedTable[currentSpeedIdx];
        lastTime = beats[i].timeSec;

        if (i % 16 == 0 && i > 0) {
            int targetSpeed = (beats[i].energy > 0.42f) ? 3 : (beats[i].energy > 0.26f ? 2 : (beats[i].energy < 0.12f ? 0 : 1));
            if (targetSpeed != lastPortalIdx) {
                levelStr += fmt::format("1,{},2,{},3,{};", speedPortalIDs[targetSpeed], currentX, currentY + 45.0f);
                currentSpeedIdx = lastPortalIdx = targetSpeed;
            }
        }

        int pattern = i % 4;
        if (pattern == 0 || pattern == 2) {
            int orbID = (beats[i].energy > 0.30f) ? 36 : 141;
            levelStr += fmt::format("1,{},2,{},3,{};1,{},2,{},3,{};1,{},2,{},3,{};", blockID, currentX - 30.0f, currentY - 30.0f, blockID, currentX, currentY - 30.0f, orbID, currentX, currentY + 30.0f);
            if (style == DecoStyle::CyberGlow) levelStr += fmt::format("1,1888,2,{},3,{},21,1;", currentX, currentY - 30.0f);
            else if (style == DecoStyle::Modern) levelStr += fmt::format("1,503,2,{},3,{};", currentX, currentY - 30.0f);
        } else if (pattern == 1) {
            currentY = std::min(currentY + 30.0f, 255.0f);
            levelStr += fmt::format("1,{},2,{},3,{};1,{},2,{},3,{};", blockID, currentX, currentY - 30.0f, spikeID, currentX, currentY - 60.0f);
        } else {
            currentY = std::max(currentY - 30.0f, 105.0f);
            levelStr += fmt::format("1,{},2,{},3,{};1,35,2,{},3,{};", blockID, currentX, currentY - 30.0f, currentX, currentY - 12.0f);
        }
    }
    return levelStr;
}
class LayoutGenPopup : public geode::Popup {
protected:
    EditorUI* m_editorUI = nullptr;
    DecoStyle m_selectedStyle = DecoStyle::Modern;
    float m_density = 0.6f;
    CCLabelBMFont* m_styleLabel = nullptr;
    CCLabelBMFont* m_densityLabel = nullptr;

    bool init(EditorUI* editorUI) {
        if (!Popup::init(340.f, 220.f)) return false;
        m_editorUI = editorUI;
        this->setTitle("Beat Layout Generator");
        auto winSize = m_mainLayer->getContentSize();

        m_styleLabel = CCLabelBMFont::create("Deco Style: Modern", "goldFont.fnt");
        m_styleLabel->setScale(0.65f);
        m_styleLabel->setPosition({ winSize.width / 2, winSize.height - 65.f });
        m_mainLayer->addChild(m_styleLabel);

        auto cycleStyleBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Switch Deco", "goldFont.fnt", "GJ_button_04.png", 0.7f), this, menu_selector(LayoutGenPopup::onCycleStyle));
        cycleStyleBtn->setPosition({ winSize.width / 2, winSize.height - 98.f });

        m_densityLabel = CCLabelBMFont::create("Click Density: Medium", "bigFont.fnt");
        m_densityLabel->setScale(0.5f);
        m_densityLabel->setPosition({ winSize.width / 2, winSize.height - 132.f });
        m_mainLayer->addChild(m_densityLabel);

        auto cycleDensBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Switch Density", "goldFont.fnt", "GJ_button_05.png", 0.7f), this, menu_selector(LayoutGenPopup::onCycleDensity));
        cycleDensBtn->setPosition({ winSize.width / 2, winSize.height - 162.f });

        auto genBtn = CCMenuItemSpriteExtra::create(ButtonSprite::create("Generate Layout!", "goldFont.fnt", "GJ_button_01.png", 0.85f), this, menu_selector(LayoutGenPopup::onGenerate));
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
        const char* names[3] = { "Deco Style: 1.9 Classic", "Deco Style: Modern", "Deco Style: Cyber Glow" };
        m_styleLabel->setString(names[next]);
    }

    void onCycleDensity(CCObject*) {
        if (m_density < 0.4f) { m_density = 0.6f; m_densityLabel->setString("Click Density: Medium"); }
        else if (m_density < 0.8f) { m_density = 0.9f; m_densityLabel->setString("Click Density: High (Fast)"); }
        else { m_density = 0.25f; m_densityLabel->setString("Click Density: Low (Chill)"); }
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
        FLAlertLayer::create("Layout Generated!", fmt::format("Spawned {} beat-synced sections!", beats.size()).c_str(), "Awesome")->show();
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
