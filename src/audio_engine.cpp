#include "audio_engine.h"
#include <SPI.h>
#include <FS.h>
#include <SD.h>

#include "AudioFileSourceSD.h"
#include "AudioFileSourceID3.h"
#include "AudioGeneratorMP3.h"
#include "AudioGeneratorMP3a.h"
#include "AudioGeneratorWAV.h"
#include "AudioOutput.h"

struct StereoFrame {
    int16_t l;
    int16_t r;
};

static SPIClass sdSpi(VSPI);
static StereoFrame ringBuffer[RING_FRAMES];
static volatile uint32_t ringWrite = 0;
static volatile uint32_t ringRead  = 0;
static volatile uint64_t totalFramesPlayed = 0;

static SemaphoreHandle_t audioMutex = nullptr;
static volatile bool isPlaying = false;
static volatile bool isPaused  = false;
static volatile bool trackFinishedFlag = false;
static volatile uint32_t audioUnderruns = 0;
static volatile int currentAudioRate = 44100;

static bool sdMounted = false;
static std::vector<TrackItem> playlist;
static int currentTrackIdx = -1;
static uint32_t stateVersion = 0;
static String lastErrorMsg = "";

static AudioFileSourceSD  *audioFile = nullptr;
static AudioFileSourceID3 *id3File   = nullptr;
static AudioGenerator     *audioGen  = nullptr;

static inline uint32_t ringUsed() {
    uint32_t w = ringWrite, r = ringRead;
    return (w >= r) ? (w - r) : (RING_FRAMES - r + w);
}
static inline uint32_t ringFree() {
    return (RING_FRAMES - 1) - ringUsed();
}
static inline void ringPush(int16_t l, int16_t r) {
    uint32_t w = ringWrite;
    ringBuffer[w].l = l;
    ringBuffer[w].r = r;
    ringWrite = (w + 1) % RING_FRAMES;
}
static inline void ringClear() {
    ringRead = 0;
    ringWrite = 0;
}

class AudioOutputRing : public AudioOutput {
public:
    virtual bool begin() override {
        sourceRate = 44100;
        rateAccum = 0;
        return true;
    }
    virtual bool SetRate(int hz) override {
        sourceRate = (hz > 0) ? hz : 44100;
        hertz = sourceRate;
        currentAudioRate = sourceRate;
        return true;
    }
    virtual bool SetChannels(int chan) override {
        channels = (uint8_t)chan;
        return true;
    }
    virtual bool ConsumeSample(int16_t sample[2]) override {
        MakeSampleStereo16(sample);

        if (sourceRate == 44100) {
            if (ringFree() < 1) return false;
            ringPush(sample[0], sample[1]);
            totalFramesPlayed++;
            return true;
        } else {
            if (ringFree() < 2) return false;
            rateAccum += 44100;
            while (rateAccum >= sourceRate) {
                rateAccum -= sourceRate;
                ringPush(sample[0], sample[1]);
                totalFramesPlayed++;
            }
            return true;
        }
    }
    virtual bool stop() override { return true; }

private:
    int sourceRate = 44100;
    int rateAccum = 0;
};

static AudioOutputRing *audioOut = nullptr;

static uint32_t estimateDurationSec(const String &path, bool isWav) {
    File f = SD.open(path, FILE_READ);
    if (!f) return 0;
    uint32_t fsize = (uint32_t)f.size();

    if (isWav) {
        if (fsize <= 44) { f.close(); return 0; }
        uint8_t hdr[44];
        f.read(hdr, 44);
        f.close();
        uint32_t byteRate = hdr[28] | (hdr[29] << 8) | (hdr[30] << 16) | (hdr[31] << 24);
        return (byteRate > 0) ? (fsize - 44) / byteRate : 0;
    }

    uint32_t offset = 0;
    uint8_t id3[10];
    if (f.read(id3, 10) == 10 && id3[0] == 'I' && id3[1] == 'D' && id3[2] == '3') {
        offset = 10 + (((uint32_t)(id3[6] & 0x7F) << 21) |
                       ((uint32_t)(id3[7] & 0x7F) << 14) |
                       ((uint32_t)(id3[8] & 0x7F) << 7)  |
                        (uint32_t)(id3[9] & 0x7F));
    }
    f.seek(offset);

    static const uint16_t brTable[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    uint32_t bitrateKbps = 128;
    uint8_t prev = 0;
    for (int i = 0; i < 2048 && f.available(); i++) {
        uint8_t b = f.read();
        if (prev == 0xFF && (b & 0xE0) == 0xE0) {
            if (f.available()) {
                uint8_t b2 = f.read();
                int idx = (b2 >> 4) & 0x0F;
                if (brTable[idx] > 0) {
                    bitrateKbps = brTable[idx];
                    break;
                }
            }
        }
        prev = b;
    }
    f.close();
    if (fsize <= offset) return 0;
    return (uint32_t)(((uint64_t)(fsize - offset) * 8ULL) / (bitrateKbps * 1000ULL));
}

static void scanSdAudioRecursive(const String &dirPath, int depth) {
    if (depth > 3 || playlist.size() >= MAX_TRACKS) return;
    File dir = SD.open(dirPath);
    if (!dir || !dir.isDirectory()) return;

    File entry = dir.openNextFile();
    while (entry && playlist.size() < MAX_TRACKS) {
        String raw = String(entry.name());
        int sl = raw.lastIndexOf('/');
        String shortName = (sl >= 0) ? raw.substring(sl + 1) : raw;

        if (shortName.length() > 0 && !shortName.startsWith(".") && shortName != "System Volume Information") {
            String fullPath = (dirPath == "/") ? ("/" + shortName) : (dirPath + "/" + shortName);
            if (entry.isDirectory()) {
                entry.close();
                scanSdAudioRecursive(fullPath, depth + 1);
                entry = dir.openNextFile();
                continue;
            } else {
                String lower = shortName;
                lower.toLowerCase();
                if (lower.endsWith(".mp3") || lower.endsWith(".wav")) {
                    bool isWav = lower.endsWith(".wav");
                    entry.close();
                    TrackItem t;
                    t.name = shortName.substring(0, shortName.length() - 4);
                    t.path = fullPath;
                    t.isWav = isWav;
                    t.durationSec = estimateDurationSec(fullPath, isWav);
                    playlist.push_back(t);
                    entry = dir.openNextFile();
                    continue;
                }
            }
        }
        entry.close();
        entry = dir.openNextFile();
    }
    dir.close();
}

static void audioTaskFn(void *param) {
    for (;;) {
        if (isPlaying && !isPaused) {
            if (xSemaphoreTake(audioMutex, pdMS_TO_TICKS(5)) == pdTRUE) {
                if (isPlaying && !isPaused && ringFree() >= 64) {
                    bool running = true;
                    uint32_t t0 = millis();
                    while (ringFree() >= 64 && running && (millis() - t0) < 25) {
                        running = audioGen ? audioGen->loop() : false;
                    }
                    if (!running) {
                        isPlaying = false;
                        trackFinishedFlag = true;
                    }
                }
                xSemaphoreGive(audioMutex);
            }
            vTaskDelay(pdMS_TO_TICKS(2));
        } else {
            vTaskDelay(pdMS_TO_TICKS(15));
        }
    }
}

void audio_init() {
    audioMutex = xSemaphoreCreateMutex();

    sdSpi.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);
    sdMounted = SD.begin(SD_CS_PIN, sdSpi, 20000000);
    if (sdMounted) {
        scanSdAudioRecursive("/", 0);
    }

    audioOut = new AudioOutputRing();
    audioOut->SetGain(1.0f);
    xTaskCreatePinnedToCore(audioTaskFn, "AudioTask", 4096, nullptr, 2, nullptr, 1);
}

void audio_stop() {
    if (audioMutex) xSemaphoreTake(audioMutex, portMAX_DELAY);
    isPlaying = false;
    isPaused = false;
    trackFinishedFlag = false;
    delay(20);
    if (audioGen)  { audioGen->stop();   delete audioGen;  audioGen = nullptr; }
    if (id3File)   { id3File->close();   delete id3File;   id3File = nullptr; }
    if (audioFile) { audioFile->close(); delete audioFile; audioFile = nullptr; }
    ringClear();
    stateVersion++;
    if (audioMutex) xSemaphoreGive(audioMutex);
}

bool audio_play_track(int idx) {
    if (playlist.empty()) return false;
    if (idx < 0) idx = (int)playlist.size() - 1;
    if (idx >= (int)playlist.size()) idx = 0;

    audio_stop();

    if (audioMutex) xSemaphoreTake(audioMutex, portMAX_DELAY);
    currentTrackIdx = idx;
    totalFramesPlayed = 0;
    audioUnderruns = 0;
    lastErrorMsg = "";

    const TrackItem &t = playlist[idx];
    audioFile = new AudioFileSourceSD(t.path.c_str());
    if (!audioFile || !audioFile->isOpen()) {
        lastErrorMsg = "Erreur ouverture SD";
        if (audioMutex) xSemaphoreGive(audioMutex);
        audio_stop();
        return false;
    }

    bool ok = false;
    if (t.isWav) {
        audioGen = new AudioGeneratorWAV();
        ok = audioGen->begin(audioFile, audioOut);
    } else {
        id3File = new AudioFileSourceID3(audioFile);
        audioGen = new AudioGeneratorMP3();
        ok = audioGen->begin(id3File, audioOut);
        if (!ok) {
            delete audioGen;
            delete id3File;
            audioFile->seek(0, SEEK_SET);
            id3File = new AudioFileSourceID3(audioFile);
            audioGen = new AudioGeneratorMP3a();
            ok = audioGen->begin(id3File, audioOut);
        }
    }

    if (ok) {
        uint32_t preStart = millis();
        while (ringFree() >= 128 && (millis() - preStart) < 20) {
            if (!audioGen->loop()) break;
        }
        isPlaying = true;
        isPaused = false;
        stateVersion++;
        if (audioMutex) xSemaphoreGive(audioMutex);
        Serial.printf("Lecture OK: %s (%d Hz, Heap=%u)\n", t.path.c_str(), currentAudioRate, ESP.getFreeHeap());
        return true;
    } else {
        lastErrorMsg = "Erreur lecture fichier";
        if (audioMutex) xSemaphoreGive(audioMutex);
        audio_stop();
        return false;
    }
}

void audio_toggle_pause() {
    if (!isPlaying) {
        if (!playlist.empty()) {
            audio_play_track(currentTrackIdx >= 0 ? currentTrackIdx : 0);
        }
    } else {
        isPaused = !isPaused;
        stateVersion++;
    }
}

void audio_loop() {
    if (trackFinishedFlag) {
        trackFinishedFlag = false;
        audio_play_track(currentTrackIdx + 1);
    }
}

int32_t audio_read_bt_frames(void *destFrames, int32_t frameCount) {
    StereoFrame *out = (StereoFrame *)destFrames;
    if (!isPlaying || isPaused) {
        memset(out, 0, frameCount * sizeof(StereoFrame));
        return frameCount;
    }

    int32_t avail = (int32_t)ringUsed();
    int32_t toRead = min(frameCount, avail);

    for (int32_t i = 0; i < toRead; i++) {
        uint32_t r = ringRead;
        out[i] = ringBuffer[r];
        ringRead = (r + 1) % RING_FRAMES;
    }
    if (toRead < frameCount) {
        audioUnderruns++;
        memset(&out[toRead], 0, (frameCount - toRead) * sizeof(StereoFrame));
    }
    return frameCount;
}

bool audio_is_playing()                 { return isPlaying; }
bool audio_is_paused()                  { return isPaused; }
bool audio_is_sd_mounted()              { return sdMounted; }
int  audio_get_current_index()          { return currentTrackIdx; }
uint32_t audio_get_elapsed_sec()        { return (uint32_t)(totalFramesPlayed / 44100ULL); }
uint32_t audio_get_state_version()      { return stateVersion; }
const char* audio_get_last_error()      { return lastErrorMsg.c_str(); }
const std::vector<TrackItem>& audio_get_playlist() { return playlist; }
uint32_t audio_get_ring_used()          { return ringUsed(); }
uint32_t audio_get_underruns()          { return audioUnderruns; }