#pragma once

#include "Audio/AudioCaptureManager.h"
#include "Audio/CaptureTypes.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace nbridge
{
class MediaJobService;

class NBridgeAudioProcessor final : public juce::AudioProcessor
{
public:
    NBridgeAudioProcessor();
    ~NBridgeAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "nBridge"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destinationData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    //==========================================================================
    bool startCapture();
    void stopCapture();
    bool isCaptureActive() const noexcept;

    CaptureSource getSourceMode() const;
    void setSourceMode (CaptureSource source);

    juce::String getDeviceId() const;
    juce::String getDeviceName() const;
    void setSystemDevice (const juce::String& deviceId, const juce::String& deviceName);

    uint32_t getApplicationPid() const;
    juce::String getApplicationName() const;
    juce::String getApplicationPath() const;
    void setApplication (const ApplicationInfo& application);

    int getRequestedCaptureSampleRate() const;
    void setRequestedCaptureSampleRate (int sampleRate);

    int getBufferMilliseconds() const;
    void setBufferMilliseconds (int milliseconds);

    bool getAutoReconnect() const;
    void setAutoReconnect (bool enabled);

    CaptureStatus getCaptureStatus() const;
    CaptureStatistics getCaptureStatistics() const;
    CaptureState getCaptureState() const noexcept;

    float getMeterLeft() const noexcept;
    float getMeterRight() const noexcept;
    float getCurrentGainDb() const noexcept;

    // Media Tools background jobs outlive the editor. The service is created
    // with the processor and destroyed when the host unloads the plugin.
    MediaJobService& getMediaJobs() noexcept;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    juce::AudioProcessorValueTreeState apvts;

private:
    CaptureConfig buildCaptureConfig (int destinationSampleRate) const;
    void readSettingsFromState();
    void readUserSettings();
    void resetRealtimeState() noexcept;
    void applyGainAndMeter (juce::AudioBuffer<float>& buffer, int frames, bool signalAvailable) noexcept;

    AudioCaptureManager captureManager;
    std::unique_ptr<MediaJobService> mediaJobs;

    std::atomic<float>* gainParameter = nullptr;

    mutable std::mutex settingsMutex;
    CaptureSource sourceMode = CaptureSource::SystemAudio;
    juce::String deviceId;
    juce::String deviceName;
    uint32_t applicationPid = 0;
    juce::String applicationName;
    juce::String applicationPath;
    int requestedCaptureSampleRate = 0;
    int bufferMilliseconds = 60;
    bool autoReconnect = true;

    std::atomic<double> currentSampleRate { 48000.0 };
    int preparedBlockSize = 512;
    std::vector<float> interleavedScratch;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> gainSmoother;
    std::atomic<float> meterLeft { 0.0f };
    std::atomic<float> meterRight { 0.0f };

    uint64_t observedSessionEpoch = 0;
    std::atomic<bool> outputPrimed { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NBridgeAudioProcessor)
};
} // namespace nbridge
