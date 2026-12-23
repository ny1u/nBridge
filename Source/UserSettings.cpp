#include "UserSettings.h"

#include <mutex>

namespace nbridge::user_settings
{
namespace
{
constexpr const char* rootTag = "NBRIDGE_USER_SETTINGS";

struct Store
{
    Store() = default;

    juce::ValueTree tree;
    std::mutex mutex;
    bool loaded = false;
};

Store& store()
{
    static Store instance;
    return instance;
}

juce::File settingsFile()
{
    // Tests and portable setups can keep their preferences out of the real
    // user profile by pointing this variable at another file.
    const auto overridePath = juce::SystemStats::getEnvironmentVariable (
        "NBRIDGE_USER_SETTINGS_FILE", {});
    if (overridePath.isNotEmpty())
        return juce::File (overridePath);

    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("nBridge")
        .getChildFile ("user-settings.xml");
}

void loadIfNeeded()
{
    auto& s = store();
    if (s.loaded)
        return;

    s.loaded = true;
    s.tree = juce::ValueTree (juce::Identifier (rootTag));

    const auto file = settingsFile();
    if (! file.existsAsFile())
        return;

    const auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName (rootTag))
        return;

    const auto parsed = juce::ValueTree::fromXml (*xml);
    if (parsed.isValid())
        s.tree = parsed;
}

void writeLocked (Store& s)
{
    const auto file = settingsFile();
    const auto folder = file.getParentDirectory();

    if (! folder.isDirectory() && ! folder.createDirectory().wasOk())
        return;

    const auto xml = s.tree.createXml();
    if (xml == nullptr)
        return;

    // replaceWithText writes a temporary file and renames it, so a failed or
    // interrupted write cannot leave a half-written settings file behind.
    file.replaceWithText (xml->toString());
}
} // namespace

juce::File getFile()
{
    return settingsFile();
}

bool hasValue (const juce::Identifier& name)
{
    auto& s = store();
    const std::lock_guard<std::mutex> lock (s.mutex);
    loadIfNeeded();
    return s.tree.hasProperty (name);
}

juce::var getValue (const juce::Identifier& name, const juce::var& fallback)
{
    auto& s = store();
    const std::lock_guard<std::mutex> lock (s.mutex);
    loadIfNeeded();

    const auto value = s.tree.getProperty (name);
    return value.isVoid() ? fallback : value;
}

juce::String getString (const juce::Identifier& name, const juce::String& fallback)
{
    const auto value = getValue (name);
    return value.isVoid() ? fallback : value.toString();
}

int getInt (const juce::Identifier& name, int fallback)
{
    const auto value = getValue (name);
    return value.isVoid() ? fallback : static_cast<int> (value);
}

double getDouble (const juce::Identifier& name, double fallback)
{
    const auto value = getValue (name);
    return value.isVoid() ? fallback : static_cast<double> (value);
}

bool getBool (const juce::Identifier& name, bool fallback)
{
    const auto value = getValue (name);
    return value.isVoid() ? fallback : static_cast<bool> (value);
}

void setValue (const juce::Identifier& name, const juce::var& value)
{
    auto& s = store();
    const std::lock_guard<std::mutex> lock (s.mutex);
    loadIfNeeded();

    s.tree.setProperty (name, value, nullptr);
    writeLocked (s);
}

void setString (const juce::Identifier& name, const juce::String& value)
{
    setValue (name, value);
}

void setInt (const juce::Identifier& name, int value)
{
    setValue (name, value);
}

void setDouble (const juce::Identifier& name, double value)
{
    setValue (name, value);
}

void setBool (const juce::Identifier& name, bool value)
{
    setValue (name, value);
}

void flush()
{
    auto& s = store();
    const std::lock_guard<std::mutex> lock (s.mutex);
    loadIfNeeded();
    writeLocked (s);
}

void reload()
{
    auto& s = store();
    const std::lock_guard<std::mutex> lock (s.mutex);
    s.loaded = false;
    loadIfNeeded();
}
} // namespace nbridge::user_settings
