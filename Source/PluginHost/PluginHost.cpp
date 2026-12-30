#include "PluginHost.h"
#include "../Instruments/BuiltInInstruments.h"
#include "../Mixer/BuiltInEffects.h"

namespace sf
{
static juce::AudioPluginFormat* findVST3 (const juce::AudioPluginFormatManager& m)
{
    for (auto* f : m.getFormats())
        if (f->getName() == "VST3")
            return f;
    return nullptr;
}

PluginHost::PluginHost (const juce::File& folder)
    : juce::Thread ("Plugin scan"),
      listFile (folder.getChildFile ("Plugins.xml")), loadingMarker (folder.getChildFile (".loading-plugin"))
{
    juce::addDefaultFormatsToManager (formats);
    formats.addFormat (createBuiltInFormat());

    if (const auto xml = juce::parseXML (listFile))
    {
        if (auto* list = xml->getChildByName ("KNOWNPLUGINS"))
            known.recreateFromXml (*list);
        favourites.addTokens (xml->getStringAttribute ("favourites"), "\n", {});
        extraFolders.addTokens (xml->getStringAttribute ("folders"), "\n", {});
        favourites.removeEmptyStrings();
        extraFolders.removeEmptyStrings();
    }

    // Still here from last time? Then loading that plugin ended the app.
    if (loadingMarker.existsAsFile())
    {
        known.addToBlacklist (loadingMarker.loadFileAsString().trim());
        loadingMarker.deleteFile();
        save();
    }
}

PluginHost::~PluginHost()
{
    stopThread (15000);
    cancelPendingUpdate();
}

void PluginHost::save()
{
    juce::XmlElement xml ("PLUGINS");
    xml.setAttribute ("favourites", favourites.joinIntoString ("\n"));
    xml.setAttribute ("folders", extraFolders.joinIntoString ("\n"));
    xml.addChildElement (known.createXml().release());
    listFile.getParentDirectory().createDirectory();
    xml.writeTo (listFile);
}

//==============================================================================
juce::FileSearchPath PluginHost::getFolders() const
{
    juce::FileSearchPath paths;
    if (auto* f = findVST3 (formats))
        paths = f->getDefaultLocationsToSearch();
    for (auto& e : extraFolders)
        paths.addIfNotAlreadyThere (juce::File (e));
    return paths;
}

void PluginHost::setExtraFolders (const juce::StringArray& f)
{
    extraFolders = f;
    save();
    sendChangeMessage();
}

juce::String PluginHost::getScanningName() const
{
    const juce::ScopedLock l (nameLock);
    return scanningName;
}

void PluginHost::startScan (bool everything)
{
    if (isThreadRunning())
        return;

    scanEverything = everything;
    scanPaths = getFolders();
    progress = 0.0f;
    startThread();
    sendChangeMessage();
}

void PluginHost::stopScan() { signalThreadShouldExit(); }

void PluginHost::retryFailed()
{
    known.clearBlacklistedFiles();
    startScan (false);
}

void PluginHost::run()
{
    auto* format = findVST3 (formats);
    if (format == nullptr)
        return;

    const auto scanner = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    const auto files = format->searchPathsForPlugins (scanPaths, true, false);

    // Forget plugins that have been uninstalled.
    for (auto& d : known.getTypes())
        if (! format->doesPluginStillExist (d))
            known.removeType (d);

    for (int i = 0; i < files.size() && ! threadShouldExit(); ++i)
    {
        progress = (float) i / (float) files.size();
        {
            const juce::ScopedLock l (nameLock);
            scanningName = juce::File::createFileWithoutCheckingPath (files[i]).getFileNameWithoutExtension();
        }

        if (known.getBlacklistedFiles().contains (files[i]) || (! scanEverything && known.isListingUpToDate (files[i], *format)))
            continue;

        juce::OwnedArray<juce::PluginDescription> found;
        const bool ok = inspect (scanner, files[i], this, found);

        if (threadShouldExit())
            break;

        if (! ok)
            known.addToBlacklist (files[i]);
        for (auto* d : found)
            known.addType (*d);

        triggerAsyncUpdate();
    }

    progress = 1.0f;
    triggerAsyncUpdate();
}

bool PluginHost::inspect (const juce::File& scanner, const juce::String& plugin, juce::Thread* thread,
                          juce::OwnedArray<juce::PluginDescription>& found)
{
    const juce::TemporaryFile result (".xml");
    juce::ChildProcess child;

    if (! child.start (juce::StringArray { scanner.getFullPathName(), scannerFlag, plugin, result.getFile().getFullPathName() }, 0))
        return false;

    // Generous, because licensed plugins can be slow to start the first time.
    const auto deadline = juce::Time::getMillisecondCounter() + 90000;
    while (child.isRunning())
    {
        if ((thread != nullptr && thread->threadShouldExit()) || juce::Time::getMillisecondCounter() > deadline)
        {
            child.kill();
            return false;
        }
        juce::Thread::sleep (20);
    }

    const auto xml = juce::parseXML (result.getFile());
    if (xml == nullptr)
        return false;                    // crashed before finishing

    for (auto* e : xml->getChildIterator())
    {
        auto d = std::make_unique<juce::PluginDescription>();
        if (d->loadFromXml (*e))
            found.add (d.release());
    }
    return ! found.isEmpty();
}

void PluginHost::runScannerIfRequested (const juce::StringArray& args)
{
    const int i = args.indexOf (scannerFlag);
    if (i < 0 || i + 2 >= args.size())
        return;

   #if JUCE_MAC
    juce::Process::setDockIconVisible (false);
   #endif
    juce::AudioPluginFormatManager manager;
    juce::addDefaultFormatsToManager (manager);
    juce::XmlElement xml ("FOUND");

    if (auto* format = findVST3 (manager))
    {
        juce::OwnedArray<juce::PluginDescription> found;
        format->findAllTypesForFile (found, args[i + 1].unquoted());
        for (auto* d : found)
            xml.addChildElement (d->createXml().release());
    }

    xml.writeTo (juce::File (args[i + 2].unquoted()));
    std::_Exit (0);                      // skip plugin clean-up code, a common place to hang
}

//==============================================================================
std::vector<juce::PluginDescription> PluginHost::getEffects() const
{
    auto effects = getBuiltInEffects();
    const auto builtIn = (std::ptrdiff_t) effects.size();
    for (auto& d : known.getTypes())
        if (! d.isInstrument && d.numInputChannels > 0)
            effects.push_back (d);

    std::sort (effects.begin() + builtIn, effects.end(), [] (auto& a, auto& b)
    {
        const int m = a.manufacturerName.compareIgnoreCase (b.manufacturerName);
        return m != 0 ? m < 0 : a.name.compareIgnoreCase (b.name) < 0;
    });
    return effects;
}

std::vector<juce::PluginDescription> PluginHost::getInstruments() const
{
    auto result = getBuiltInInstruments();
    const auto builtIn = (std::ptrdiff_t) result.size();
    for (auto d : known.getTypes())
        if (d.isInstrument || d.numInputChannels == 0)
        {
            d.isInstrument = true;
            result.push_back (d);
        }
    std::sort (result.begin() + builtIn, result.end(), [] (auto& x, auto& y) { return x.name.compareIgnoreCase (y.name) < 0; });
    return result;
}

bool PluginHost::isFavourite (const juce::PluginDescription& d) const { return favourites.contains (d.createIdentifierString()); }

void PluginHost::setFavourite (const juce::PluginDescription& d, bool on)
{
    if (on) favourites.addIfNotAlreadyThere (d.createIdentifierString());
    else    favourites.removeString (d.createIdentifierString());
    save();
    sendChangeMessage();
}

std::shared_ptr<PluginSlot> PluginHost::load (const juce::PluginDescription& d, double rate, juce::String& error, bool withSidechain)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (known.getBlacklistedFiles().contains (d.fileOrIdentifier))
    {
        error = d.name + " is switched off because it crashed before. Use Retry Failed in the Plugins window to try it again.";
        return {};
    }

    loadingMarker.getParentDirectory().createDirectory();
    loadingMarker.replaceWithText (d.fileOrIdentifier);

    auto slot = PluginSlot::create (formats.createPluginInstance (d, rate, PluginSlot::maxBlock, error), rate, d.isInstrument, error, withSidechain);
    if (slot == nullptr && error.isEmpty())
        error = d.name + " couldn't be loaded.";

    loadingMarker.deleteFile();
    return slot;
}
} // namespace sf
