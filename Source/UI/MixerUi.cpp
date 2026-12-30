#include "MixerUi.h"
#include "../Mixer/BuiltInEffects.h"

namespace sf
{
namespace lanes
{
static bool isLevel (const juce::String& target) { return target == "gain" || target.startsWith ("send:"); }

/** The insert and parameter index a "param:" target refers to. */
static std::pair<int, int> findParameter (const TrackData& t, const juce::String& target)
{
    for (int i = 0; i < (int) t.inserts.size(); ++i)
        if (const auto prefix = "param:" + t.inserts[(size_t) i].id + ":"; target.startsWith (prefix))
            return { i, target.substring (prefix.length()).getIntValue() };
    return { -1, -1 };
}

juce::String nameOf (const SessionController& s, const juce::String& id, const juce::String& target)
{
    if (target == "gain") return "Level";
    if (target == "pan")  return "Pan";
    if (target == "mute") return "Mute";
    const auto* t = s.getTrack (id);
    if (t == nullptr)
        return {};
    if (target.startsWith ("send:"))
    {
        const auto* bus = s.getTrack (target.substring (5));
        return bus != nullptr ? "Send to " + bus->name : juce::String();
    }
    const auto [insert, index] = findParameter (*t, target);
    if (const auto slot = s.getSlot (id, insert))
        if (auto* p = slot->getPlugin().getParameters()[index])
            return p->getName (40) + " (" + slot->getPlugin().getName() + ")";
    return "Missing plugin";
}

juce::String textFor (const SessionController& s, const juce::String& id, const juce::String& target, float v)
{
    if (isLevel (target)) return v <= -60.0f ? juce::String ("-inf dB") : juce::String (v, 1) + " dB";
    if (target == "mute") return v >= 0.5f ? "Muted" : "On";
    if (target == "pan")
    {
        const int percent = juce::roundToInt (std::abs (v) * 100.0f);
        return percent == 0 ? juce::String ("Centre") : juce::String (percent) + (v < 0 ? "% left" : "% right");
    }
    if (const auto* t = s.getTrack (id))
    {
        const auto [insert, index] = findParameter (*t, target);
        if (const auto slot = s.getSlot (id, insert))
            if (auto* p = slot->getPlugin().getParameters()[index])
                return p->getText (v, 20) + " " + p->getLabel();
    }
    return juce::String (v, 2);
}

static const juce::NormalisableRange<float>& levelRange()
{
    static const auto r = [] { juce::NormalisableRange<float> x (-60.0f, 10.0f); x.setSkewForCentre (-12.0f); return x; }();      // the same travel as a fader
    return r;
}

float toHeight (const juce::String& target, float v)
{
    if (isLevel (target)) return levelRange().convertTo0to1 (juce::jlimit (-60.0f, 10.0f, v));
    if (target == "pan")  return (1.0f - v) * 0.5f;                     // left at the top
    if (target == "mute") return v >= 0.5f ? 0.0f : 1.0f;
    return v;
}

float fromHeight (const juce::String& target, float h)
{
    h = juce::jlimit (0.0f, 1.0f, h);
    if (isLevel (target)) return h <= 0.0f ? -80.0f : levelRange().convertFrom0to1 (h);
    if (target == "pan")  return std::abs (h - 0.5f) < 0.03f ? 0.0f : 1.0f - 2.0f * h;
    if (target == "mute") return h < 0.5f ? 1.0f : 0.0f;
    return h;
}

juce::PopupMenu menu (SessionController& s, const juce::String& id, const juce::String& current, std::function<void (juce::String)> chosen)
{
    juce::PopupMenu m;
    const auto* t = s.getTrack (id);
    if (t == nullptr)
        return m;

    const auto add = [&] (juce::PopupMenu& to, const juce::String& text, const juce::String& target)
    {
        juce::PopupMenu::Item item (text);
        item.isTicked = target == current;
        if (s.isAutomated (id, target))
            item.colour = colours::accent.brighter (0.4f);
        item.action = [chosen, target] { chosen (target); };
        to.addItem (std::move (item));
    };

    add (m, "Level", "gain");
    if (! t->isVca && t->id != "master")
    {
        add (m, "Pan", "pan");
        add (m, "Mute", "mute");
        for (auto& send : t->sends)
            add (m, nameOf (s, id, "send:" + send.target), "send:" + send.target);
    }

    if (! t->inserts.empty())
        m.addSeparator();
    for (int i = 0; i < (int) t->inserts.size(); ++i)
    {
        const auto slot = s.getSlot (id, i);
        if (slot == nullptr)
            continue;
        const auto prefix = "param:" + t->inserts[(size_t) i].id + ":";
        const auto& parameters = slot->getPlugin().getParameters();

        juce::PopupMenu sub;
        if (const int last = slot->getLastTouched(); last >= 0)
        {
            add (sub, "Last moved: " + parameters[last]->getName (40), prefix + juce::String (last));
            sub.addSeparator();
        }
        constexpr int page = 32;
        juce::PopupMenu part;
        for (int p = 0; p < parameters.size(); ++p)
        {
            if (parameters[p]->isAutomatable())
                add (parameters.size() <= page ? sub : part, parameters[p]->getName (40), prefix + juce::String (p));
            if (parameters.size() > page && (p % page == page - 1 || p + 1 == parameters.size()))
            {
                sub.addSubMenu (juce::String (p / page * page + 1) + " to " + juce::String (p + 1), part);
                part.clear();
            }
        }
        m.addSubMenu (t->inserts[(size_t) i].name, sub);
    }
    return m;
}
} // namespace lanes

//==============================================================================
void addBusItems (juce::PopupMenu& m, SessionController& s, const juce::String& id, const juce::String& ticked, std::function<void (juce::String)> chosen)
{
    for (auto& t : s.getData().tracks)
        if (t.isBus && t.id != id)
            m.addItem (t.name, mix::canRoute (s.getData(), id, t.id), t.id == ticked, [chosen, bus = t.id] { chosen (bus); });
    m.addSeparator();
    m.addItem ("New bus", [&s, chosen] { if (const auto bus = s.addBus(); bus.isNotEmpty()) chosen (bus); });
}

juce::PopupMenu newBusMenu (PluginUi& ui)
{
    const auto withEffect = [&ui] (const juce::String& name, const char* effect)
    {
        const auto bus = ui.session.addBus (name);
        for (auto& d : getBuiltInEffects())
            if (d.name == effect && bus.isNotEmpty())
            {
                if (const auto r = ui.session.addPlugin (bus, d); r.failed())
                    return juce::NullCheckedInvocation::invoke (ui.onProblem, r);
                auto& p = ui.session.getSlot (bus, 0)->getPlugin();
                for (int i = 0; i < p.getNumPrograms(); ++i)
                    if (p.getProgramName (i).startsWith ("On a bus"))
                        p.setCurrentProgram (i);
            }
    };
    juce::PopupMenu m;
    m.addItem ("Bus", [&ui] { ui.session.addBus(); });
    m.addItem ("Reverb bus", [withEffect] { withEffect ("Reverb", "581 Reverb"); });
    m.addItem ("Delay bus", [withEffect] { withEffect ("Delay", "581 Delay"); });
    m.addSeparator();
    m.addItem ("VCA fader", [&ui] { ui.session.addVca(); });
    return m;
}

//==============================================================================
SendRack::SendRack (PluginUi& u, juce::String trackId) : ui (u), id (std::move (trackId))
{
    ui.session.addChangeListener (this);
    setTooltip ("Sends to buses. Drag across one to set its level, click its light to switch it off, or right-click for more.");
}

void SendRack::paint (juce::Graphics& g)
{
    const auto* t = track();
    if (t == nullptr)
        return;

    const auto label = [&] (juce::Rectangle<int> r, const juce::String& text, juce::Colour c, juce::Justification j)
    {
        g.setColour (c);
        g.setFont (juce::FontOptions (11.0f));
        g.drawFittedText (text, r.reduced (3, 0), j, 1, 0.75f);
    };
    const int count = (int) t->sends.size();

    if (isCompact())
    {
        const auto r = getLocalBounds().reduced (0, 1);
        g.setColour (colours::field);
        g.fillRoundedRectangle (r.toFloat(), 3.0f);
        return label (r, count == 0 ? juce::String ("Send") : "Send " + juce::String (count), count == 0 ? colours::dimText : colours::text, juce::Justification::centred);
    }

    for (int i = 0; i <= count; ++i)
    {
        auto r = juce::Rectangle<int> (0, i * rowHeight, getWidth(), rowHeight).reduced (0, 1);
        if (r.getBottom() > getHeight())
            break;
        g.setColour (i < count ? colours::control : colours::field);
        g.fillRoundedRectangle (r.toFloat(), 3.0f);
        if (i == count)
        {
            label (r, "+ Send", colours::dimText, juce::Justification::centred);
            break;
        }

        const auto& s = t->sends[(size_t) i];
        const auto target = "send:" + s.target;
        const float level = ui.session.getLiveValue (id, target);
        g.setColour (s.on ? colours::accent : colours::field);
        g.fillEllipse (r.removeFromLeft (16).toFloat().withSizeKeepingCentre (7.0f, 7.0f));
        g.setColour ((s.on ? colours::accent : colours::dimText).withAlpha (0.35f));
        g.fillRoundedRectangle (r.toFloat().withWidth ((float) r.getWidth() * lanes::toHeight (target, level)), 3.0f);
        const auto* bus = ui.session.getTrack (s.target);
        label (r, (s.preFader ? "Pre " : "") + (bus != nullptr ? bus->name : juce::String()), s.on ? colours::text : colours::dimText, juce::Justification::centredLeft);
        if (target == dragging || r.getWidth() > 130)
            label (r, lanes::textFor (ui.session, id, target, level), colours::text, juce::Justification::centredRight);
    }
}

void SendRack::addSend()
{
    juce::PopupMenu m;
    addBusItems (m, ui.session, id, {}, [&u = ui, track = id] (const juce::String& bus)
    {
        if (const auto r = u.session.addSend (track, bus); r.failed())
            juce::NullCheckedInvocation::invoke (u.onProblem, r);
    });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

void SendRack::showMenu (const SendData& send)
{
    juce::PopupMenu m;
    const auto change = [&s = ui.session, track = id, bus = send.target] (std::function<void (SendData&)> f)
    {
        s.editTrack (track, [&] (TrackData& t) { for (auto& x : t.sends) if (x.target == bus) f (x); }, "Change Send");
    };
    m.addItem ("On", true, send.on, [change] { change ([] (SendData& s) { s.on = ! s.on; }); });
    m.addItem ("Before the fader", true, send.preFader, [change] { change ([] (SendData& s) { s.preFader = ! s.preFader; }); });
    m.addItem ("Show automation", [&s = ui.session, track = id, bus = send.target] { s.editTrack (track, [&] (TrackData& t) { t.shownLane = "send:" + bus; }); });
    m.addSeparator();
    m.addItem ("Remove send", ! ui.session.isRecording(), false, [&s = ui.session, track = id, bus = send.target] { s.removeSend (track, bus); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

void SendRack::mouseDown (const juce::MouseEvent& e)
{
    const auto* t = track();
    if (t == nullptr)
        return;

    if (isCompact())
    {
        if (t->sends.empty())
            return addSend();
        auto full = std::make_unique<SendRack> (ui, id);
        full->setSize (230, ((int) t->sends.size() + 2) * rowHeight);
        juce::CallOutBox::launchAsynchronously (std::move (full), getScreenBounds(), nullptr);
        return;
    }

    const int row = e.y / rowHeight;
    if (row >= (int) t->sends.size())
    {
        if (row == (int) t->sends.size())
            addSend();
        return;
    }

    const auto send = t->sends[(size_t) row];
    if (e.mods.isPopupMenu())
        return showMenu (send);
    if (e.x < 16)
        return ui.session.editTrack (id, [&] (TrackData& d) { d.sends[(size_t) row].on = ! send.on; }, "Switch Send");

    dragging = "send:" + send.target;
    ui.session.beginTouch (id, dragging);
    startHeight = lanes::toHeight (dragging, ui.session.getStaticValue (id, dragging));
    repaint();
}

void SendRack::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging.isEmpty() || e.getDistanceFromDragStartX() == 0)
        return;
    const float scale = e.mods.isCommandDown() ? 0.2f : 1.0f;
    ui.session.setControl (id, dragging, lanes::fromHeight (dragging, startHeight + scale * (float) e.getDistanceFromDragStartX() / (float) juce::jmax (60, getWidth() - 16)));
    repaint();
}

void SendRack::mouseUp (const juce::MouseEvent&)
{
    if (dragging.isNotEmpty())
        ui.session.endTouch (id, std::exchange (dragging, {}));
    repaint();
}

void SendRack::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto* t = track();
    if (const int row = e.y / rowHeight; t != nullptr && ! isCompact() && e.x >= 16 && row < (int) t->sends.size())
        ui.session.setControl (id, "send:" + t->sends[(size_t) row].target, 0.0f);
    repaint();
}
} // namespace sf
