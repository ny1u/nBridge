#include "PluginProcessor.h"

#include "MediaTools/MediaJobService.h"
#include "PluginEditor.h"
#include "UserSettings.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace nbridge
{
namespace
{
juce::String gainToText (float value, int)
{
    if (value <= -59.95f)
        return "-60.0 dB";

    return juce::String (value, 1) + " dB";
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout NBridgeAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto gainRange = juce::NormalisableRange<float> (-60.0f, 24.0f, 0.1f);
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "gain", 1 },
        "Input Gain",
        gainRange,
        0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (gainToText)));

    return layout;
}

NBridgeAudioProcessor::NBridgeAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "NBRIDGE_STATE", createParameterLayout())
{
    gainParameter = apvts.getRawParameterValue ("gain");
    interleavedScratch.assign (16384 * 2, 0.0f);
    mediaJobs = std::make_unique<MediaJobService>();
    readSettingsFromState();
    readUserSettings();
    gainSmoother.reset (48000.0, 0.02);
}

NBridgeAudioProcessor::~NBridgeAudioProcessor()
{
    // Joins any running media worker before the plugin unloads. Downloads are
    // cancelled only here (host shutdown) or by an explicit user action.
    mediaJobs.reset();

    captureManager.stop();

    // The gain is a host parameter, but the last value should also come back
    // when the next project starts without its own saved value.
    if (gainParameter != nullptr)
        user_settings::setDouble ("gainDb", static_cast<double> (gainParameter->load()));
}

MediaJobService& NBridgeAudioProcessor::getMediaJobs() noexcept
{
    return *mediaJobs;
}

bool NBridgeAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto input = layouts.getMainInputChannelSet();
    const auto output = layouts.getMainOutputChannelSet();

    if (output != juce::AudioChannelSet::stereo())
        return false;

    // The input is never mixed into the output; accepting the host's stereo
    // input keeps the bridge insertable as a normal effect. Hosts that offer a
    // sidechain-free bus can also disable it.
    return input.isDisabled() || input == juce::AudioChannelSet::stereo();
}

void NBridgeAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const auto newSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    const auto rateChanged = std::abs (
        newSampleRate - currentSampleRate.load (std::memory_order_acquire)) > 0.5;

    if (captureManager.isActive() && rateChanged)
    {
        CaptureConfig config;
        {
            const std::lock_guard<std::mutex> lock (settingsMutex);
            config = buildCaptureConfig (static_cast<int> (std::lround (newSampleRate)));
        }

        captureManager.stop();
        captureManager.start (config);
    }

    currentSampleRate.store (newSampleRate, std::memory_order_release);
    preparedBlockSize = std::max (64, samplesPerBlock);

    const auto requiredSamples = static_cast<size_t> (std::max (preparedBlockSize, 8192)) * 2;
    if (interleavedScratch.size() < requiredSamples)
        interleavedScratch.resize (requiredSamples, 0.0f);

    gainSmoother.reset (newSampleRate, 0.02);
    gainSmoother.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (gainParameter != nullptr ? gainParameter->load() : 0.0f));

    outputPrimed = false;
    observedSessionEpoch = captureManager.getSessionEpoch();
    captureManager.getFifo().snapToWriter();
}

void NBridgeAudioProcessor::releaseResources()
{
    // Capture is intentionally independent from the host transport and from
    // releaseResources(). The user controls its lifetime explicitly.
}

void NBridgeAudioProcessor::resetRealtimeState() noexcept
{
    meterLeft.store (0.0f, std::memory_order_relaxed);
    meterRight.store (0.0f, std::memory_order_relaxed);
    outputPrimed = false;
}

void NBridgeAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                          juce::MidiBuffer& midi)
{
    juce::ignoreUnused (midi);
    juce::ScopedNoDenormals noDenormals;

    buffer.clear();

    auto mainBuffer = getBusBuffer (buffer, false, 0);
    const auto numOutputChannels = mainBuffer.getNumChannels();
    const auto frames = mainBuffer.getNumSamples();

    if (numOutputChannels == 0 || frames <= 0)
        return;

    const auto epoch = captureManager.getSessionEpoch();
    if (epoch != observedSessionEpoch)
    {
        captureManager.getFifo().snapToWriter();
        observedSessionEpoch = epoch;
        outputPrimed = false;
    }

    auto& fifo = captureManager.getFifo();
    const auto state = captureManager.getState();
    if (state != CaptureState::Capturing)
    {
        // No source is writing while Starting/Reconnecting/Error. Drop audio
        // from the previous WASAPI stream so a reconnect starts with fresh
        // samples instead of replaying stale audio or an old partial packet.
        fifo.snapToWriter();
        resetRealtimeState();
        return;
    }

    const auto target = captureManager.getTargetFrames();

    if (target == 0)
    {
        resetRealtimeState();
        return;
    }

    auto available = fifo.getAvailableFrames();
    const auto highWater = target > (std::numeric_limits<uint32_t>::max() / 4)
        ? std::numeric_limits<uint32_t>::max()
        : target * 4;

    if (available > highWater)
    {
        const auto discarded = available - target;
        fifo.discardOldest (discarded);
        captureManager.reportOverrun (discarded);
        available = fifo.getAvailableFrames();
    }

    if (! outputPrimed)
    {
        if (available < target)
        {
            resetRealtimeState();
            return;
        }

        outputPrimed = true;
    }

    auto remaining = static_cast<uint32_t> (frames);
    uint32_t destinationOffset = 0;
    bool underrun = false;

    auto* leftOut = mainBuffer.getWritePointer (0);
    auto* rightOut = numOutputChannels > 1 ? mainBuffer.getWritePointer (1) : nullptr;

    while (remaining > 0)
    {
        const auto chunk = std::min<uint32_t> (
            remaining,
            static_cast<uint32_t> (interleavedScratch.size() / 2));
        const auto got = fifo.read (interleavedScratch.data(), chunk);

        for (uint32_t i = 0; i < got; ++i)
        {
            const auto destination = static_cast<size_t> (destinationOffset + i);
            const auto source = static_cast<size_t> (i) * 2;
            leftOut[destination] = interleavedScratch[source];

            if (rightOut != nullptr)
                rightOut[destination] = interleavedScratch[source + 1];
        }

        if (got < chunk)
        {
            underrun = true;
            outputPrimed = false;
            break;
        }

        destinationOffset += got;
        remaining -= got;
    }

    if (underrun)
        captureManager.reportUnderrun();

    applyGainAndMeter (mainBuffer, frames, true);
}

void NBridgeAudioProcessor::applyGainAndMeter (juce::AudioBuffer<float>& buffer,
                                               int frames,
                                               bool signalAvailable) noexcept
{
    const auto gainDb = gainParameter != nullptr ? gainParameter->load() : 0.0f;
    const auto targetGain = signalAvailable
        ? juce::Decibels::decibelsToGain (gainDb)
        : 0.0f;

    gainSmoother.setTargetValue (targetGain);

    auto* left = buffer.getWritePointer (0);
    auto* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr;
    float peakLeft = 0.0f;
    float peakRight = 0.0f;

    for (int sample = 0; sample < frames; ++sample)
    {
        const auto gain = gainSmoother.getNextValue();
        left[sample] *= gain;
        peakLeft = std::max (peakLeft, std::abs (left[sample]));

        if (right != nullptr)
        {
            right[sample] *= gain;
            peakRight = std::max (peakRight, std::abs (right[sample]));
        }
    }

    meterLeft.store (peakLeft, std::memory_order_relaxed);
    meterRight.store (peakRight, std::memory_order_relaxed);
}

bool NBridgeAudioProcessor::startCapture()
{
    if (captureManager.isActive())
        return true;

    CaptureConfig config;
    {
        const std::lock_guard<std::mutex> lock (settingsMutex);
        config = buildCaptureConfig (static_cast<int> (std::lround (
            currentSampleRate.load (std::memory_order_acquire))));
    }

    return captureManager.start (config);
}

void NBridgeAudioProcessor::stopCapture()
{
    captureManager.stop();
    resetRealtimeState();
}

bool NBridgeAudioProcessor::isCaptureActive() const noexcept
{
    return captureManager.isActive();
}

CaptureSource NBridgeAudioProcessor::getSourceMode() const
{
    const std::lock_guard<std::mutex> lock (settingsMutex);
    return sourceMode;
}

void NBridgeAudioProcessor::setSourceMode (CaptureSource source)
{
    {
        const std::lock_guard<std::mutex> lock (settingsMutex);
        sourceMode = source;
        apvts.state.setProperty ("sourceMode", static_cast<int> (source), nullptr);
    }

    user_settings::setInt ("sourceMode", static_cast<int> (source));
}

juce::String NBridgeAudioProcessor::getDeviceId() const
{
    const std::lock_guard<std::mutex> lock (settingsMutex);
    return deviceId;
}

juce::String NBridgeAudioProcessor::getDeviceName() const
{
    const std::lock_guard<std::mutex> lock (settingsMutex);
    return deviceName;
}

void NBridgeAudioProcessor::setSystemDevice (const juce::String& newDeviceId,
                                             const juce::String& newDeviceName)
{
    {
        const std::lock_guard<std::mutex> lock (settingsMutex);
        deviceId = newDeviceId;
        deviceName = newDeviceName;
        apvts.state.setProperty ("deviceId", deviceId, nullptr);
        apvts.state.setProperty ("deviceName", deviceName, nullptr);
    }

    user_settings::setString ("deviceId", newDeviceId);
    user_settings::setString ("deviceName", newDeviceName);
}

uint32_t NBridgeAudioProcessor::getApplicationPid() const
{
    const std::lock_guard<std::mutex> lock (settingsMutex);
    return applicationPid;
}

juce::String NBridgeAudioProcessor::getApplicationName() const
{
    const std::lock_guard<std::mutex> lock (settingsMutex);
    return applicationName;
}

juce::String NBridgeAudioProcessor::getApplicationPath() const
{
    const std::lock_guard<std::mutex> lock (settingsMutex);
    return applicationPath;
}

void NBridgeAudioProcessor::setApplication (const ApplicationInfo& application)
{
    {
        const std::lock_guard<std::mutex> lock (settingsMutex);
        applicationPid = application.pid;
        applicationName = application.name;
        applicationPath = application.executablePath;
        apvts.state.setProperty ("applicationPid", static_cast<int> (applicationPid), nullptr);
        apvts.state.setProperty ("applicationName", applicationName, nullptr);
        apvts.state.setProperty ("applicationPath", applicationPath, nullptr);
    }

    user_settings::setInt ("applicationPid", static_cast<int> (application.pid));
    user_settings::setString ("applicationName", application.name);
    user_settings::setString ("applicationPath", application.executablePath);
}

int NBridgeAudioProcessor::getRequestedCaptureSampleRate() const
{
    const std::lock_guard<std::mutex> lock (settingsMutex);
    return requestedCaptureSampleRate;
}

void NBridgeAudioProcessor::setRequestedCaptureSampleRate (int sampleRate)
{
    bool wasActive = false;
    {
        const std::lock_guard<std::mutex> lock (settingsMutex);
        requestedCaptureSampleRate = sampleRate;
        apvts.state.setProperty ("captureSampleRate", requestedCaptureSampleRate, nullptr);
        wasActive = captureManager.isActive();
    }

    user_settings::setInt ("captureSampleRate", sampleRate);

    if (wasActive)
    {
        captureManager.stop();
        startCapture();
    }
}

int NBridgeAudioProcessor::getBufferMilliseconds() const
{
    const std::lock_guard<std::mutex> lock (settingsMutex);
    return bufferMilliseconds;
}

void NBridgeAudioProcessor::setBufferMilliseconds (int milliseconds)
{
    int applied = 0;
    {
        const std::lock_guard<std::mutex> lock (settingsMutex);
        bufferMilliseconds = juce::jlimit (20, 250, milliseconds);
        applied = bufferMilliseconds;
        captureManager.setBufferMilliseconds (bufferMilliseconds);
        apvts.state.setProperty ("bufferMilliseconds", bufferMilliseconds, nullptr);
    }

    user_settings::setInt ("bufferMilliseconds", applied);
}

bool NBridgeAudioProcessor::getAutoReconnect() const
{
    const std::lock_guard<std::mutex> lock (settingsMutex);
    return autoReconnect;
}

void NBridgeAudioProcessor::setAutoReconnect (bool enabled)
{
    {
        const std::lock_guard<std::mutex> lock (settingsMutex);
        autoReconnect = enabled;
        captureManager.setAutoReconnect (enabled);
        apvts.state.setProperty ("autoReconnect", enabled, nullptr);
    }

    user_settings::setBool ("autoReconnect", enabled);

    // Switching reconnection ON while the capture sits in a failed state
    // (it stopped because reconnection was off) resumes it right away.
    if (enabled && captureManager.getState() == CaptureState::Error)
        startCapture();
}

CaptureStatus NBridgeAudioProcessor::getCaptureStatus() const
{
    return captureManager.getStatus();
}

CaptureStatistics NBridgeAudioProcessor::getCaptureStatistics() const
{
    return captureManager.getStatistics();
}

CaptureState NBridgeAudioProcessor::getCaptureState() const noexcept
{
    return captureManager.getState();
}

float NBridgeAudioProcessor::getMeterLeft() const noexcept
{
    return meterLeft.load (std::memory_order_relaxed);
}

float NBridgeAudioProcessor::getMeterRight() const noexcept
{
    return meterRight.load (std::memory_order_relaxed);
}

float NBridgeAudioProcessor::getCurrentGainDb() const noexcept
{
    return gainParameter != nullptr ? gainParameter->load() : 0.0f;
}

CaptureConfig NBridgeAudioProcessor::buildCaptureConfig (int destinationSampleRate) const
{
    CaptureConfig config;
    config.source = sourceMode;
    config.deviceId = deviceId;
    config.deviceName = deviceName;
    config.processId = applicationPid;
    config.applicationName = applicationName;
    config.executablePath = applicationPath;
    config.destinationSampleRate = destinationSampleRate > 0 ? destinationSampleRate : 48000;
    config.requestedCaptureSampleRate = requestedCaptureSampleRate;
    config.bufferMilliseconds = bufferMilliseconds;
    config.autoReconnect = autoReconnect;
    return config;
}

void NBridgeAudioProcessor::readSettingsFromState()
{
    sourceMode = static_cast<CaptureSource> (juce::jlimit (
        0, 1, static_cast<int> (apvts.state.getProperty ("sourceMode", 0))));
    deviceId = apvts.state.getProperty ("deviceId", "").toString();
    deviceName = apvts.state.getProperty ("deviceName", "").toString();
    applicationPid = static_cast<uint32_t> (
        static_cast<int> (apvts.state.getProperty ("applicationPid", 0)));
    applicationName = apvts.state.getProperty ("applicationName", "").toString();
    applicationPath = apvts.state.getProperty ("applicationPath", "").toString();
    requestedCaptureSampleRate = static_cast<int> (
        apvts.state.getProperty ("captureSampleRate", 0));
    bufferMilliseconds = juce::jlimit (20, 250,
        static_cast<int> (apvts.state.getProperty ("bufferMilliseconds", 60)));
    autoReconnect = static_cast<bool> (
        apvts.state.getProperty ("autoReconnect", true));

    captureManager.setAutoReconnect (autoReconnect);
    captureManager.setBufferMilliseconds (bufferMilliseconds);
}

void NBridgeAudioProcessor::readUserSettings()
{
    sourceMode = static_cast<CaptureSource> (juce::jlimit (
        0, 1, user_settings::getInt ("sourceMode", static_cast<int> (sourceMode))));
    deviceId = user_settings::getString ("deviceId", deviceId);
    deviceName = user_settings::getString ("deviceName", deviceName);
    applicationPid = static_cast<uint32_t> (
        user_settings::getInt ("applicationPid", static_cast<int> (applicationPid)));
    applicationName = user_settings::getString ("applicationName", applicationName);
    applicationPath = user_settings::getString ("applicationPath", applicationPath);
    requestedCaptureSampleRate = user_settings::getInt ("captureSampleRate",
                                                        requestedCaptureSampleRate);
    bufferMilliseconds = juce::jlimit (20, 250,
        user_settings::getInt ("bufferMilliseconds", bufferMilliseconds));
    autoReconnect = user_settings::getBool ("autoReconnect", autoReconnect);

    captureManager.setAutoReconnect (autoReconnect);
    captureManager.setBufferMilliseconds (bufferMilliseconds);

    // Mirror the restored preferences into the project state so a host that
    // only remembers plugin state still recalls the same selection.
    apvts.state.setProperty ("sourceMode", static_cast<int> (sourceMode), nullptr);
    apvts.state.setProperty ("deviceId", deviceId, nullptr);
    apvts.state.setProperty ("deviceName", deviceName, nullptr);
    apvts.state.setProperty ("applicationPid", static_cast<int> (applicationPid), nullptr);
    apvts.state.setProperty ("applicationName", applicationName, nullptr);
    apvts.state.setProperty ("applicationPath", applicationPath, nullptr);
    apvts.state.setProperty ("captureSampleRate", requestedCaptureSampleRate, nullptr);
    apvts.state.setProperty ("bufferMilliseconds", bufferMilliseconds, nullptr);
    apvts.state.setProperty ("autoReconnect", autoReconnect, nullptr);

    if (user_settings::hasValue ("gainDb"))
    {
        if (auto* gain = apvts.getParameter ("gain"))
        {
            const auto db = juce::jlimit (-60.0f, 24.0f,
                static_cast<float> (user_settings::getDouble ("gainDb", 0.0)));
            gain->setValueNotifyingHost (gain->convertTo0to1 (db));
        }
    }
}

void NBridgeAudioProcessor::getStateInformation (juce::MemoryBlock& destinationData)
{
    std::lock_guard<std::mutex> lock (settingsMutex);
    auto state = apvts.copyState();
    state.setProperty ("sourceMode", static_cast<int> (sourceMode), nullptr);
    state.setProperty ("deviceId", deviceId, nullptr);
    state.setProperty ("deviceName", deviceName, nullptr);
    state.setProperty ("applicationPid", static_cast<int> (applicationPid), nullptr);
    state.setProperty ("applicationName", applicationName, nullptr);
    state.setProperty ("applicationPath", applicationPath, nullptr);
    state.setProperty ("captureSampleRate", requestedCaptureSampleRate, nullptr);
    state.setProperty ("bufferMilliseconds", bufferMilliseconds, nullptr);
    state.setProperty ("autoReconnect", autoReconnect, nullptr);

    if (const auto xml = state.createXml())
        copyXmlToBinary (*xml, destinationData);
}

void NBridgeAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    captureManager.stop();

    const auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    const auto tree = juce::ValueTree::fromXml (*xml);
    if (! tree.isValid())
        return;

    {
        const std::lock_guard<std::mutex> lock (settingsMutex);
        apvts.replaceState (tree);
        readSettingsFromState();
    }

    // Last-used values follow the user globally; the project remains the
    // primary record while it is open.
    user_settings::setInt ("sourceMode", static_cast<int> (getSourceMode()));
    user_settings::setString ("deviceId", getDeviceId());
    user_settings::setString ("deviceName", getDeviceName());
    user_settings::setInt ("applicationPid", static_cast<int> (getApplicationPid()));
    user_settings::setString ("applicationName", getApplicationName());
    user_settings::setString ("applicationPath", getApplicationPath());
    user_settings::setInt ("captureSampleRate", getRequestedCaptureSampleRate());
    user_settings::setInt ("bufferMilliseconds", getBufferMilliseconds());
    user_settings::setBool ("autoReconnect", getAutoReconnect());

    resetRealtimeState();
}

juce::AudioProcessorEditor* NBridgeAudioProcessor::createEditor()
{
    return new NBridgeAudioProcessorEditor (*this);
}
} // namespace nbridge

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new nbridge::NBridgeAudioProcessor();
}
