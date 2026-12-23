#pragma once

#include <juce_data_structures/juce_data_structures.h>

namespace nbridge::user_settings
{
// Global preferences that follow the user between projects and DAW sessions.
// They live in a small XML file in the user's application-data folder, not in
// the host project state. Reads never overwrite the file, so a fresh start with
// no saved values keeps defaults without destroying anything.

juce::File getFile();

bool hasValue (const juce::Identifier& name);
juce::var getValue (const juce::Identifier& name, const juce::var& fallback = {});
juce::String getString (const juce::Identifier& name, const juce::String& fallback = {});
int getInt (const juce::Identifier& name, int fallback);
double getDouble (const juce::Identifier& name, double fallback);
bool getBool (const juce::Identifier& name, bool fallback);

void setValue (const juce::Identifier& name, const juce::var& value);
void setString (const juce::Identifier& name, const juce::String& value);
void setInt (const juce::Identifier& name, int value);
void setDouble (const juce::Identifier& name, double value);
void setBool (const juce::Identifier& name, bool value);

// Writes the current values to disk. setValue()/setInt()/... save immediately;
// this is only needed to flush values written directly to the shared tree.
void flush();

// Reloads from disk, discarding pending in-memory changes. Mainly for tests.
void reload();
} // namespace nbridge::user_settings
