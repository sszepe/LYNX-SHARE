#include "ui/VfxEditors.h"

#include <algorithm>
#include <array>
#include <random>
#include <type_traits>

#include <juce_gui_extra/juce_gui_extra.h>

#include "core/Vfx.h"
#include "core/NoteFxPerformance.h"
#include "core/SessionIds.h"
#include "core/VfxScript.h"
#include "engine/Text.h"
#include "ui/I18n.h"
#include "ui/Theme.h"
#include "ui/ToolWindow.h"
#include "ui/ValueControl.h"

namespace lynx
{
namespace
{
juce::String keyName (int key)
{
    return juce::MidiMessage::getMidiNoteName (std::clamp (key, 0, 127), true, true, 4);
}

juce::String pitchClassName (int pc)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return names[((pc % 12) + 12) % 12];
}

// A small knob with LYNX's control contract (drag, Ctrl = fine, wheel, Alt / middle-click / double-click reset,
// right-click: type a value / reset)
class Knob final : public juce::Component
{
public:
    Knob (ui::ValueSpec s, std::function<double()> get, std::function<void (double)> set)
        : spec (std::move (s)), getter (std::move (get)), setter (std::move (set))
    {
        setRepaintsOnMouseActivity (true);
        ui::setHint (*this, spec.name, true, false);
    }

    void paint (juce::Graphics& g) override
    {
        const auto value = getter();
        if (box) // (a value box: the caption above, the value in a field; dragged like the knob)
        {
            auto area = getLocalBounds().toFloat();
            g.setColour (theme::colour::textSecondary);
            g.setFont (theme::font (theme::type::caption));
            g.drawText (caption, area.removeFromTop (15.0f), juce::Justification::centredLeft);
            g.setColour (isMouseOverOrDragging() ? theme::colour::bg5 : theme::colour::bg4);
            g.fillRoundedRectangle (area, 3.0f);
            g.setColour (theme::colour::textPrimary);
            g.setFont (theme::font (theme::type::small));
            g.drawText (spec.text (value), area, juce::Justification::centred);
            return;
        }
        const auto v = juce::jlimit (0.0, 1.0, (value - spec.minimum) / juce::jmax (1e-9, spec.maximum - spec.minimum));
        auto area = getLocalBounds().toFloat();
        const auto label = area.removeFromBottom (14.0f);
        const auto valueArea = area.removeFromBottom (13.0f);
        const auto size = juce::jmin (area.getWidth(), area.getHeight()) - 4.0f;
        const auto box = juce::Rectangle<float> (size, size).withCentre (area.getCentre());
        constexpr float sweep = juce::MathConstants<float>::pi * 1.5f;
        g.setColour (theme::colour::bg4);
        g.fillEllipse (box.reduced (4.0f));
        juce::Path track, arc;
        const auto radius = size * 0.5f - 1.5f;
        track.addCentredArc (box.getCentreX(), box.getCentreY(), radius, radius, 0.0f, -sweep * 0.5f, sweep * 0.5f, true);
        g.setColour (theme::colour::knobTrack);
        g.strokePath (track, juce::PathStrokeType (3.0f));
        // bipolar knobs light from the centre
        const auto bipolar = spec.minimum < 0.0 && spec.maximum > 0.0;
        const auto from = bipolar ? 0.5 : 0.0;
        arc.addCentredArc (box.getCentreX(), box.getCentreY(), radius, radius, 0.0f, -sweep * 0.5f + sweep * (float) std::min (from, v),
                           -sweep * 0.5f + sweep * (float) std::max (from, v), true);
        g.setColour (isMouseOverOrDragging() ? theme::colour::accent : theme::colour::knobArc);
        g.strokePath (arc, juce::PathStrokeType (3.0f));
        const auto angle = -sweep * 0.5f + sweep * (float) v;
        const auto tip = box.getCentre() + juce::Point<float> (std::sin (angle), -std::cos (angle)) * (radius - 5.0f);
        g.drawLine (box.getCentreX(), box.getCentreY(), tip.x, tip.y, 2.0f);
        g.setColour (theme::colour::textPrimary);
        g.setFont (theme::font (theme::type::caption));
        g.drawText (spec.text (value), valueArea, juce::Justification::centred);
        g.setColour (theme::colour::textSecondary);
        g.drawText (caption, label, juce::Justification::centred);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            ui::showValueMenu (*this, nullptr, spec, getter(), [this] (double v) { change (v); });
            return;
        }
        if (ui::isResetClick (e))
        {
            change (spec.defaultValue);
            return;
        }
        drag.begin (e, getter());
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag.isActive())
            change (drag.update (e, spec));
    }
    void mouseUp (const juce::MouseEvent&) override { drag.end(); }
    void mouseDoubleClick (const juce::MouseEvent&) override { change (spec.defaultValue); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (const auto v = ui::wheelValue (getter(), e, w, spec))
            change (*v);
    }

    juce::String caption;
    bool box = false;

private:
    void change (double v)
    {
        v = juce::jlimit (spec.minimum, spec.maximum, v);
        if (spec.interval > 0.0)
            v = spec.minimum + std::round ((v - spec.minimum) / spec.interval) * spec.interval;
        setter (v);
        repaint();
    }

    ui::ValueSpec spec;
    std::function<double()> getter;
    std::function<void (double)> setter;
    ui::ValueDrag drag;
};

ui::ValueSpec intSpec (const juce::String& name, int lo, int hi, int def, std::function<juce::String (double)> text = nullptr)
{
    ui::ValueSpec s;
    s.name = name;
    s.minimum = lo;
    s.maximum = hi;
    s.defaultValue = def;
    s.interval = 1.0;
    s.pixelsForRange = std::clamp ((double) (hi - lo) * 6.0, 120.0, 300.0);
    if (text)
    {
        s.toText = text;
        s.fromText = ui::inverseOf (text, lo, hi);
    }
    else
        s.toText = [] (double v) { return juce::String ((int) std::lround (v)); };
    return s;
}

// What every body gets: the plugin's FL state and a way to change it, and the running instrument (may be null)
class Body : public juce::Component
{
public:
    using Edit = std::function<void (std::vector<std::uint8_t>&)>;
    std::function<void (Edit)> edit;
    std::function<std::shared_ptr<Instrument>()> running;
    // the running processor's monitor, kept alive by `keep` (null when nothing runs)
    vfx::Monitor* monitor (std::shared_ptr<Instrument>& keep) const
    {
        keep = running ? running() : nullptr;
        auto* p = keep != nullptr ? keep->noteProcessor() : nullptr;
        return p != nullptr ? &p->monitor() : nullptr;
    }
    virtual void refresh (const std::vector<std::uint8_t>& fl) = 0;
    virtual int preferredHeight() const { return 300; }
    virtual int preferredWidth() const { return 700; }
    // the state's tag (VFX Script: finds its running instance)
    virtual void setTag (std::uint32_t) {}
};

// ---------------------------------------------------------------------------------------------------------------
// VFX Key Mapper: inputs (one octave) down, outputs across; the controls above

class KeyMapperBody final : public Body
{
public:
    static constexpr int lowest = -12, columns = 36; // outputs: an octave below the row's octave to an octave above (FL's range)

    KeyMapperBody()
    {
        enable.setButtonText (tr ("Enable"));
        enable.onClick = [this] { change ([on = enable.getToggleState()] (vfx::KeyMapperSettings& s) { s.enabled = on; }); };
        addAndMakeVisible (enable);
        for (const auto& [id, text] : std::vector<std::pair<int, juce::String>> {
                 { 1, tr ("All") }, { 2, tr ("All (gain-compensated)") }, { 3, tr ("Random") }, { 4, tr ("Cycle up") }, { 5, tr ("Cycle down") } })
            multimode.addItem (text, id);
        multimode.onChange = [this] { change ([m = multimode.getSelectedId() - 1] (vfx::KeyMapperSettings& s) { s.multimode = std::max (0, m); }); };
        ui::setHint (multimode, tr ("Multimode: how an input mapped to several notes plays them"));
        addAndMakeVisible (multimode);
        multimodeLabel.setText (tr ("Multimode"), juce::dontSendNotification);
        multimodeLabel.setFont (theme::font (theme::type::small));
        addAndMakeVisible (multimodeLabel);

        offset.caption = tr ("Offset");
        baseKey.caption = tr ("Base key");
        slide.caption = tr ("Pitch slide");
        addAndMakeVisible (offset);
        addAndMakeVisible (baseKey);
        addAndMakeVisible (slide);
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        settings = vfx::parseKeyMapper (fl).value_or (vfx::defaultKeyMapper());
        enable.setToggleState (settings.enabled, juce::dontSendNotification);
        multimode.setSelectedId (std::clamp (settings.multimode, 0, 4) + 1, juce::dontSendNotification);
        repaint();
        offset.repaint();
        baseKey.repaint();
        slide.repaint();
    }

    int preferredHeight() const override { return 64 + 12 * 22 + 30; }
    int preferredWidth() const override { return 64 + columns * 15 + 16; }

    void resized() override
    {
        auto top = getLocalBounds().reduced (8, 4).removeFromTop (60);
        enable.setBounds (top.removeFromLeft (90).withSizeKeepingCentre (90, 24));
        top.removeFromLeft (8);
        offset.setBounds (top.removeFromLeft (64));
        baseKey.setBounds (top.removeFromLeft (64));
        slide.setBounds (top.removeFromLeft (64));
        top.removeFromLeft (16);
        auto mm = top.removeFromLeft (200);
        multimodeLabel.setBounds (mm.removeFromTop (22));
        multimode.setBounds (mm.removeFromTop (24));
    }

    void paint (juce::Graphics& g) override
    {
        const auto grid = gridArea();
        g.setColour (theme::colour::bg0);
        g.fillRect (grid);
        const auto cw = grid.getWidth() / (float) columns, rh = grid.getHeight() / 12.0f;
        // output columns: the octaves and the black keys, labelled every C
        for (int c = 0; c < columns; ++c)
        {
            const auto value = lowest + c;
            const auto pc = ((value % 12) + 12) % 12;
            const auto black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
            const juce::Rectangle<float> col (grid.getX() + (float) c * cw, grid.getY(), cw, grid.getHeight());
            if (value >= 0 && value < 12) // the row's own octave, brighter (as FL draws it)
            {
                g.setColour (theme::colour::bg2);
                g.fillRect (col);
            }
            if (black)
            {
                g.setColour (theme::colour::bg0.withAlpha (0.55f));
                g.fillRect (col);
            }
            g.setColour (pc == 0 ? theme::colour::borderStrong : theme::colour::border);
            g.drawVerticalLine ((int) col.getX(), grid.getY(), grid.getBottom());
            if (pc == 0)
            {
                g.setColour (theme::colour::textSecondary);
                g.setFont (theme::font (theme::type::caption));
                const auto octave = value / 12;
                const auto name = pitchClassName (settings.baseKey);
                g.drawText (octave == 0 ? name : (octave > 0 ? name + " +" + juce::String (octave) : name + " " + juce::String (octave)),
                            juce::Rectangle<float> (col.getX() + 2.0f, grid.getBottom() + 2.0f, 40.0f, 14.0f), juce::Justification::centredLeft);
            }
        }
        // input rows (top = B, bottom = C, as a keyboard on its side)
        for (int r = 0; r < 12; ++r)
        {
            const auto pc = 11 - r;
            const juce::Rectangle<float> row (grid.getX(), grid.getY() + (float) r * rh, grid.getWidth(), rh);
            g.setColour (theme::colour::border);
            g.drawHorizontalLine ((int) row.getY(), grid.getX(), grid.getRight());
            const auto black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
            const juce::Rectangle<float> label (4.0f, row.getY(), grid.getX() - 8.0f, rh);
            g.setColour (black ? theme::colour::bg4 : theme::colour::bg6);
            g.fillRoundedRectangle (label.reduced (1.0f, 1.5f), 2.0f);
            g.setColour (theme::colour::textPrimary);
            g.setFont (theme::font (theme::type::small));
            g.drawText (pitchClassName (pc + settings.baseKey), label.reduced (6.0f, 0.0f), juce::Justification::centredLeft);
            // the unchanged note (a faint diagonal)
            g.setColour (theme::colour::bg5.withAlpha (0.55f));
            g.fillRect (cell (pc, pc).reduced (cw * 0.35f, rh * 0.35f));
            for (const auto value : settings.rows[(std::size_t) pc])
            {
                const auto c = cell (pc, value);
                if (c.isEmpty())
                    continue;
                g.setColour (settings.enabled ? theme::colour::accent : theme::colour::textDisabled);
                g.fillRoundedRectangle (c.reduced (1.5f), 2.5f);
            }
        }
        g.setColour (theme::colour::borderStrong);
        g.drawRect (grid);
        if (hover.has_value())
        {
            g.setColour (theme::colour::textPrimary.withAlpha (0.5f));
            g.drawRect (cell (hover->first, hover->second), 1.0f);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        auto now = cellAt (e.position);
        if (now != hover)
        {
            hover = now;
            if (hover)
                ui::setHint (*this, tr ("{0} plays {1} - left-click: add / remove, right-click: only this note, middle-click or Alt+click: reset the row",
                                        { pitchClassName (hover->first + settings.baseKey), outputName (hover->first, hover->second) }));
            repaint();
        }
    }
    void mouseExit (const juce::MouseEvent&) override
    {
        hover.reset();
        repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (const auto grid = gridArea(); e.position.x < grid.getX() && e.position.y >= grid.getY() && e.position.y < grid.getBottom())
        {
            // a click on a row's label: back to the note itself
            const auto pc = 11 - std::clamp ((int) ((e.position.y - grid.getY()) / (grid.getHeight() / 12.0f)), 0, 11);
            change ([pc] (vfx::KeyMapperSettings& s) { s.rows[(std::size_t) pc] = { pc }; });
            return;
        }
        const auto at = cellAt (e.position);
        if (! at)
            return;
        const auto [pc, value] = *at;
        if (e.mods.isMiddleButtonDown() || e.mods.isAltDown())
            change ([pc] (vfx::KeyMapperSettings& s) { s.rows[(std::size_t) pc] = { pc }; });
        else if (e.mods.isPopupMenu())
            change ([pc, value] (vfx::KeyMapperSettings& s) { s.rows[(std::size_t) pc] = { value }; });
        else
            change ([pc, value] (vfx::KeyMapperSettings& s) {
                auto& row = s.rows[(std::size_t) pc];
                if (auto it = std::find (row.begin(), row.end(), value); it != row.end())
                    row.erase (it);
                else
                    row.push_back (value); // (FL keeps the order: Cycle and Random follow it)
            });
    }

private:
    juce::Rectangle<float> gridArea() const
    {
        return getLocalBounds().toFloat().withTrimmedTop (68.0f).withTrimmedLeft (56.0f).withTrimmedRight (8.0f).withTrimmedBottom (20.0f);
    }
    juce::Rectangle<float> cell (int pc, int value) const
    {
        const auto grid = gridArea();
        const auto c = value - lowest;
        if (c < 0 || c >= columns)
            return {};
        const auto cw = grid.getWidth() / (float) columns, rh = grid.getHeight() / 12.0f;
        return { grid.getX() + (float) c * cw, grid.getY() + (float) (11 - pc) * rh, cw, rh };
    }
    std::optional<std::pair<int, int>> cellAt (juce::Point<float> p) const
    {
        const auto grid = gridArea();
        if (! grid.contains (p))
            return std::nullopt;
        const auto c = (int) ((p.x - grid.getX()) / (grid.getWidth() / (float) columns));
        const auto r = (int) ((p.y - grid.getY()) / (grid.getHeight() / 12.0f));
        return std::make_pair (11 - std::clamp (r, 0, 11), lowest + std::clamp (c, 0, columns - 1));
    }
    juce::String outputName (int pc, int value) const
    {
        const auto shift = value - pc;
        return pitchClassName (value + settings.baseKey) + " (" + (shift > 0 ? "+" : "") + juce::String (shift) + ")";
    }

    void change (std::function<void (vfx::KeyMapperSettings&)> f)
    {
        if (edit)
            edit ([f] (std::vector<std::uint8_t>& fl) {
                auto s = vfx::parseKeyMapper (fl).value_or (vfx::defaultKeyMapper());
                f (s);
                fl = vfx::writeKeyMapper (s);
            });
    }

    vfx::KeyMapperSettings settings = vfx::defaultKeyMapper();
    juce::ToggleButton enable;
    juce::ComboBox multimode;
    juce::Label multimodeLabel;
    Knob offset { intSpec (tr ("Offset (transpose)"), -12, 12, 0, [] (double v) { return (v > 0 ? "+" : "") + juce::String ((int) std::lround (v)); }),
                  [this] { return (double) settings.offset; },
                  [this] (double v) { change ([v] (vfx::KeyMapperSettings& s) { s.offset = (int) std::lround (v); }); } };
    Knob baseKey { intSpec (tr ("Base key: the note the rows and their octaves start on"), 0, 11, 0, [] (double v) { return pitchClassName ((int) std::lround (v)); }),
                   [this] { return (double) settings.baseKey; },
                   [this] (double v) { change ([v] (vfx::KeyMapperSettings& s) { s.baseKey = (int) std::lround (v); }); } };
    Knob slide { intSpec (tr ("Pitch slide: the new notes start at the played pitch and glide to their own (in steps)"), 0, 192, 0,
                          [] (double v) { const auto u = (int) std::lround (v); return juce::String (u / 48) + ":" + juce::String (u % 48).paddedLeft ('0', 2); }),
                 [this] { return (double) settings.slide; },
                 [this] (double v) { change ([v] (vfx::KeyMapperSettings& s) { s.slide = (int) std::lround (v); }); } };
    std::optional<std::pair<int, int>> hover;
};

// ---------------------------------------------------------------------------------------------------------------
// VFX Color Mapper: per note colour, the voice output it goes to and the colour it leaves with

class ColorMapperBody final : public Body
{
public:
    ColorMapperBody()
    {
        for (int c = 0; c < 16; ++c)
        {
            auto& port = ports[(std::size_t) c];
            auto& colour = colours[(std::size_t) c];
            for (int k = 0; k < 16; ++k)
            {
                port.addItem (tr ("Voice {0}", { juce::String (k + 1) }), k + 1);
                colour.addItem (tr ("Colour {0}", { juce::String (k + 1) }), k + 1);
            }
            port.onChange = [this, c] { change ([c, v = ports[(std::size_t) c].getSelectedId() - 1] (vfx::ColorMapperSettings& s) { s.port[(std::size_t) c] = std::max (0, v); }); };
            colour.onChange = [this, c] { change ([c, v = colours[(std::size_t) c].getSelectedId() - 1] (vfx::ColorMapperSettings& s) { s.colour[(std::size_t) c] = std::max (0, v); }); };
            ui::setHint (port, tr ("The voice output the notes of colour {0} go to", { juce::String (c + 1) }));
            ui::setHint (colour, tr ("The colour the notes of colour {0} leave with", { juce::String (c + 1) }));
            addAndMakeVisible (port);
            addAndMakeVisible (colour);
        }
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        settings = vfx::parseColorMapper (fl).value_or (vfx::defaultColorMapper());
        for (int c = 0; c < 16; ++c)
        {
            ports[(std::size_t) c].setSelectedId (settings.port[(std::size_t) c] + 1, juce::dontSendNotification);
            colours[(std::size_t) c].setSelectedId (settings.colour[(std::size_t) c] + 1, juce::dontSendNotification);
        }
        repaint();
    }

    int preferredHeight() const override { return 28 + 8 * 28 + 8; }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10, 4).withTrimmedTop (24);
        const auto half = area.getWidth() / 2;
        for (int c = 0; c < 16; ++c)
        {
            auto column = c < 8 ? area.withWidth (half - 10) : area.withTrimmedLeft (half + 10);
            auto row = column.withHeight (26).translated (0, (c % 8) * 28);
            row.removeFromLeft (70);
            ports[(std::size_t) c].setBounds (row.removeFromLeft ((row.getWidth() - 8) / 2));
            row.removeFromLeft (8);
            colours[(std::size_t) c].setBounds (row);
        }
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().reduced (10, 4);
        const auto half = area.getWidth() / 2;
        g.setFont (theme::font (theme::type::caption));
        g.setColour (theme::colour::textSecondary);
        for (const auto x : { area.getX(), area.getX() + half + 10 })
        {
            const auto w = half - 10 - 70;
            g.drawText (theme::caps (tr ("Note colour")), x, area.getY(), 70, 18, juce::Justification::centredLeft);
            g.drawText (theme::caps (tr ("Voice output")), x + 70, area.getY(), (w - 8) / 2, 18, juce::Justification::centredLeft);
            g.drawText (theme::caps (tr ("Colour")), x + 70 + (w - 8) / 2 + 8, area.getY(), (w - 8) / 2, 18, juce::Justification::centredLeft);
        }
        area.removeFromTop (24);
        for (int c = 0; c < 16; ++c)
        {
            auto column = c < 8 ? area.withWidth (half - 10) : area.withTrimmedLeft (half + 10);
            auto row = column.withHeight (26).translated (0, (c % 8) * 28).removeFromLeft (64).toFloat();
            g.setColour (theme::noteGroupHue (c));
            g.fillRoundedRectangle (row.removeFromLeft (26.0f).reduced (3.0f), 3.0f);
            g.setColour (theme::colour::textPrimary);
            g.setFont (theme::font (theme::type::small));
            g.drawText (juce::String (c + 1), row.reduced (4.0f, 0.0f), juce::Justification::centredLeft);
        }
    }

private:
    void change (std::function<void (vfx::ColorMapperSettings&)> f)
    {
        if (edit)
            edit ([f] (std::vector<std::uint8_t>& fl) {
                auto s = vfx::parseColorMapper (fl).value_or (vfx::defaultColorMapper());
                f (s);
                fl = vfx::writeColorMapper (s);
            });
    }

    vfx::ColorMapperSettings settings = vfx::defaultColorMapper();
    std::array<juce::ComboBox, 16> ports, colours;
};

// ---------------------------------------------------------------------------------------------------------------
// VFX Level Scaler: a tab per voice property, its curve's controls on the left, the curve on the right

class LevelScalerBody final : public Body, private juce::Timer
{
public:
    using L = vfx::LevelScalerSettings;

    ~LevelScalerBody() override { watch (false); }

    LevelScalerBody()
    {
        // FL's "Event persistence" (editor only, not saved): how long the events played stay on the graph
        persistence.caption = tr ("Persistence");
        addAndMakeVisible (persistence);
        startTimerHz (30);
        static const char* names[] = { TR_NOOP ("Velocity"), TR_NOOP ("Release"), TR_NOOP ("Fine pitch"), TR_NOOP ("Pan"), TR_NOOP ("Mod X"), TR_NOOP ("Mod Y") };
        for (int t = 0; t < L::tabCount; ++t)
        {
            auto& b = tabs[(std::size_t) t];
            b.setButtonText (tr (names[t]));
            b.setClickingTogglesState (false);
            b.setColour (juce::TextButton::buttonOnColourId, theme::colour::accentMuted);
            b.onClick = [this, t] { change ([t] (L& st) { st.selectedTab = t; }); };
            addAndMakeVisible (b);
        }
        auto knob = [this] (Knob& k, const juce::String& caption) {
            k.caption = caption;
            addAndMakeVisible (k);
        };
        knob (center, tr ("Center"));
        knob (multiply, tr ("Multiply"));
        knob (offset, tr ("Offset"));
        knob (tension, tr ("Tension"));
        knob (humanize, tr ("Humanize"));
        mode.addItem (tr ("Subtract"), 1);
        mode.addItem (tr ("Spread"), 2);
        mode.addItem (tr ("Add"), 3);
        mode.onChange = [this] { set (L::humanizeMode, mode.getSelectedId() - 1); };
        ui::setHint (mode, tr ("Humanize mode: the random part goes below the value, around it or above it"));
        addAndMakeVisible (mode);
        reset.setButtonText (tr ("Reset"));
        ui::setHint (reset, tr ("Reset all controls of this property"));
        reset.onClick = [this] { change ([] (L& st) { vfx::resetLevelScalerTab (st, st.selectedTab); }); };
        addAndMakeVisible (reset);
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        settings = vfx::parseLevelScaler (fl).value_or (vfx::defaultLevelScaler());
        for (int t = 0; t < L::tabCount; ++t)
            tabs[(std::size_t) t].setToggleState (t == settings.selectedTab, juce::dontSendNotification);
        mode.setSelectedId (std::clamp (settings.at (settings.selectedTab, L::humanizeMode), 0, 2) + 1, juce::dontSendNotification);
        for (auto* k : { &center, &multiply, &offset, &tension, &humanize })
            k->repaint();
        repaint();
    }

    int preferredHeight() const override { return 360; }
    int preferredWidth() const override { return 700; }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12, 6);
        auto top = area.removeFromTop (28);
        for (auto& b : tabs)
            b.setBounds (top.removeFromLeft (92).reduced (2, 0));
        area.removeFromTop (8);
        auto left = area.removeFromLeft (230);
        auto row1 = left.removeFromTop (92);
        for (auto* k : { &center, &multiply, &offset })
            k->setBounds (row1.removeFromLeft (76));
        auto row2 = left.removeFromTop (92);
        for (auto* k : { &tension, &humanize })
            k->setBounds (row2.removeFromLeft (76));
        auto side = row2.reduced (2, 14);
        mode.setBounds (side.removeFromTop (26));
        left.removeFromTop (8);
        auto bottom = left.removeFromTop (92);
        reset.setBounds (bottom.removeFromLeft (100).withSizeKeepingCentre (100, 26));
        bottom.removeFromLeft (10);
        persistence.setBounds (bottom.removeFromLeft (76));
        graph = area.reduced (10, 0).toFloat();
    }

    void paint (juce::Graphics& g) override
    {
        if (graph.isEmpty())
            return;
        const auto tab = settings.selectedTab;
        const auto bipolar = tab >= L::finePitch;
        const auto lo = bipolar ? -1.0 : 0.0, hi = 1.0;
        g.setColour (theme::colour::bg0);
        g.fillRoundedRectangle (graph, 4.0f);
        g.setColour (theme::colour::border);
        for (int k = 1; k < 8; ++k)
        {
            g.drawVerticalLine ((int) (graph.getX() + graph.getWidth() * (float) k / 8.0f), graph.getY(), graph.getBottom());
            g.drawHorizontalLine ((int) (graph.getY() + graph.getHeight() * (float) k / 8.0f), graph.getX(), graph.getRight());
        }
        g.setColour (theme::colour::textDisabled);
        g.setFont (theme::font (theme::type::title, true));
        g.drawText (tabs[(std::size_t) tab].getButtonText(), graph.reduced (12.0f, 8.0f), juce::Justification::topLeft);
        auto point = [&] (double u, double y) {
            return juce::Point<float> (graph.getX() + (float) u * graph.getWidth(), graph.getBottom() - (float) ((y - lo) / (hi - lo)) * graph.getHeight());
        };
        g.setColour (theme::colour::borderStrong);
        g.drawLine (juce::Line<float> (point (0.0, lo), point (1.0, hi)), 1.0f);
        juce::Path curve, upper, lower;
        constexpr int steps = 160;
        for (int k = 0; k <= steps; ++k)
        {
            const auto u = (double) k / steps;
            const auto x = lo + u * (hi - lo);
            const auto p = point (u, vfx::levelScale (settings, tab, x, lo, hi, 0.5));
            const auto a = point (u, vfx::levelScale (settings, tab, x, lo, hi, 0.0));
            const auto b = point (u, vfx::levelScale (settings, tab, x, lo, hi, 1.0));
            if (k == 0)
            {
                curve.startNewSubPath (p);
                lower.startNewSubPath (a);
                upper.startNewSubPath (b);
            }
            else
            {
                curve.lineTo (p);
                lower.lineTo (a);
                upper.lineTo (b);
            }
        }
        if (settings.at (tab, L::humanize) > 0)
        {
            juce::Path band (upper);
            for (int k = steps; k >= 0; --k)
            {
                const auto u = (double) k / steps;
                band.lineTo (point (u, vfx::levelScale (settings, tab, lo + u * (hi - lo), lo, hi, 0.0)));
            }
            band.closeSubPath();
            g.setColour (theme::colour::accent.withAlpha (0.16f));
            g.fillPath (band);
            g.setColour (theme::colour::accent.withAlpha (0.45f));
            g.strokePath (upper, juce::PathStrokeType (1.0f));
            g.strokePath (lower, juce::PathStrokeType (1.0f));
        }
        g.setColour (theme::colour::accent);
        g.strokePath (curve, juce::PathStrokeType (2.2f));
        // the events played (FL's lollipops): a stem at the input level up (or down) to what went out, fading
        const auto base = point (0.0, bipolar ? 0.0 : lo).y;
        for (const auto& m : markers)
        {
            const auto top = point (m.in, lo + m.out * (hi - lo));
            g.setColour (theme::colour::textPrimary.withAlpha (0.55f * m.alpha));
            g.drawLine (top.x, base, top.x, top.y, 1.2f);
            g.setColour (theme::colour::warning.withAlpha (m.alpha));
            g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (top));
        }
        g.setColour (theme::colour::borderStrong);
        g.drawRoundedRectangle (graph, 4.0f, 1.0f);
        g.setColour (theme::colour::textSecondary);
        g.setFont (theme::font (theme::type::caption));
        g.drawText (tr ("in"), graph.withTrimmedTop (graph.getHeight() - 16.0f).reduced (6.0f, 0.0f), juce::Justification::centredRight);
        g.drawText (tr ("out"), graph.reduced (6.0f, 4.0f).withHeight (14.0f), juce::Justification::centredRight);
    }

private:
    struct Marker
    {
        float in = 0.0f, out = 0.0f, alpha = 0.0f;
        bool rising = true;
    };

    void watch (bool on)
    {
        std::shared_ptr<Instrument> keep;
        if (auto* m = monitor (keep))
            m->watching = on;
    }

    // FL's fade per frame [DECOMP FUN_00712080]: new events come in by half the way each frame, then fall by
    // 2^f − 1 of their level, f = (16384 − persistence) / 16384 (a quarter of it on the Release tab)
    void timerCallback() override
    {
        std::shared_ptr<Instrument> keep;
        auto* m = isShowing() ? monitor (keep) : nullptr;
        if (m != nullptr)
        {
            m->watching = true;
            vfx::Monitor::Item items[64];
            for (int n; (n = m->pop (items, 64)) > 0;)
                for (int k = 0; k < n; ++k)
                    if (items[k].kind == settings.selectedTab && markers.size() < 256)
                        markers.push_back ({ std::clamp (items[k].in, 0.0f, 1.0f), std::clamp (items[k].out, 0.0f, 1.0f), 0.0f, true });
        }
        if (markers.empty())
            return;
        const auto f = std::clamp ((16384.0 - persistenceValue) / 16384.0, 0.015, 0.984);
        auto decay = (float) (std::pow (2.0, f) - 1.0);
        if (settings.selectedTab == L::release)
            decay *= 0.25f;
        for (auto& k : markers)
        {
            if (k.rising)
            {
                k.alpha += (1.0f - k.alpha) * 0.5f;
                k.rising = k.alpha < 0.97f;
            }
            else
                k.alpha -= k.alpha * decay;
        }
        std::erase_if (markers, [] (const Marker& k) { return ! k.rising && k.alpha < 0.005f; });
        repaint (graph.toNearestInt().expanded (6));
    }

    void change (std::function<void (L&)> f)
    {
        if (edit)
            edit ([f] (std::vector<std::uint8_t>& fl) {
                auto s = vfx::parseLevelScaler (fl).value_or (vfx::defaultLevelScaler());
                f (s);
                fl = vfx::writeLevelScaler (s);
            });
    }
    void set (int field, double v)
    {
        change ([field, v] (L& st) { st.at (st.selectedTab, field) = (int) std::lround (v); });
    }
    double get (int field) const { return settings.at (settings.selectedTab, field); }
    static juce::String percent (double v) { return juce::String (v * 100.0, 0) + "%"; }

    L settings = vfx::defaultLevelScaler();
    std::array<juce::TextButton, L::tabCount> tabs;
    Knob center { intSpec (tr ("Center: the input level the curve turns around"), 0, 8192, 0, [] (double v) { return percent (v / 8192.0); }),
                  [this] { return get (L::center); }, [this] (double v) { set (L::center, v); } };
    Knob multiply { intSpec (tr ("Multiply: the slope around the center (negative inverts)"), -16384, 16384, 8192,
                             [] (double v) { return juce::String::charToString (0xd7) + juce::String (v / 8192.0, 2); }),
                    [this] { return get (L::multiply); }, [this] (double v) { set (L::multiply, v); } };
    Knob offset { intSpec (tr ("Offset: moves every value up or down"), -8192, 8192, 0,
                           [] (double v) { return (v > 0 ? "+" : "") + percent (v / 8192.0); }),
                  [this] { return get (L::offset); }, [this] (double v) { set (L::offset, v); } };
    Knob tension { intSpec (tr ("Tension: bends the curve (positive rises fast, negative starts slow)"), -8192, 8192, 0,
                            [] (double v) { return (v > 0 ? "+" : "") + percent (v / 8192.0); }),
                   [this] { return get (L::tension); }, [this] (double v) { set (L::tension, v); } };
    Knob humanize { intSpec (tr ("Humanize: a random amount for each note"), 0, 16384, 0, [] (double v) { return percent (v / 16384.0); }),
                    [this] { return get (L::humanize); }, [this] (double v) { set (L::humanize, v); } };
    juce::ComboBox mode;
    juce::TextButton reset;
    juce::Rectangle<float> graph;
    std::vector<Marker> markers;
    double persistenceValue = 12288.0;
    Knob persistence { intSpec (tr ("Event persistence: how long the notes played stay on the graph"), 1, 16384, 12288,
                                [] (double v) { return percent (v / 16384.0); }),
                       [this] { return persistenceValue; }, [this] (double v) { persistenceValue = v; } };
};

// ---------------------------------------------------------------------------------------------------------------
// An FL mapping / envelope curve, edited with the mouse: drag a point, right-click (FL) or double-click to add one,
// right-click or Alt+click a point to remove it, drag a segment up or down to bend it; Alt+click a segment straightens it

class CurveEditor final : public juce::Component
{
public:
    std::function<void (const vfx::MapCurve&)> onChange;
    std::function<void (juce::Graphics&, juce::Rectangle<float>, double xMax)> drawGrid; // under the curves
    std::vector<std::pair<vfx::MapCurve, juce::Colour>> behind;                          // other curves, faint
    double fixedXMax = 0.0;  // > 0: the x range (maps: 1); else it follows the curve (envelopes)
    bool bipolar = false;    // a centre line
    int sustainPoint = -1, loopPoint = -1;
    juce::Colour colour = theme::colour::accent;
    float marker = -1.0f;    // a vertical line (x), e.g. the last note

    void setCurve (const vfx::MapCurve& c)
    {
        if (dragging < 0 && bending < 0)
            curve = c;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto area = plot();
        g.setColour (theme::colour::bg0);
        g.fillRoundedRectangle (area, 4.0f);
        const auto xMax = range();
        if (drawGrid)
            drawGrid (g, area, xMax);
        if (bipolar)
        {
            g.setColour (theme::colour::borderStrong);
            g.drawHorizontalLine ((int) area.getCentreY(), area.getX(), area.getRight());
        }
        for (const auto& [c, col] : behind)
            stroke (g, c, col.withAlpha (0.35f), 1.2f, false);
        stroke (g, curve, colour, 2.2f, true);
        for (int i = 0; i < (int) curve.points.size(); ++i)
        {
            const auto p = toScreen (curve.points[(std::size_t) i]);
            const auto r = i == hover || i == dragging ? 5.5f : 4.0f;
            g.setColour (theme::colour::bg0);
            g.fillEllipse (juce::Rectangle<float> (r * 2.0f + 2.0f, r * 2.0f + 2.0f).withCentre (p));
            g.setColour (i == sustainPoint ? theme::colour::warning : colour);
            g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (p));
        }
        if (sustainPoint >= 0 && sustainPoint < (int) curve.points.size())
        {
            const auto x = toScreen (curve.points[(std::size_t) sustainPoint]).x;
            g.setColour (theme::colour::warning.withAlpha (0.6f));
            g.drawVerticalLine ((int) x, area.getY(), area.getBottom());
            g.setFont (theme::font (theme::type::caption));
            g.drawText (tr ("sustain"), juce::Rectangle<float> (x + 3.0f, area.getY() + 2.0f, 60.0f, 14.0f), juce::Justification::centredLeft);
        }
        if (marker >= 0.0f && marker <= xMax)
        {
            g.setColour (theme::colour::textPrimary.withAlpha (0.7f));
            const auto x = area.getX() + (float) (marker / xMax) * area.getWidth();
            g.drawVerticalLine ((int) x, area.getY(), area.getBottom());
        }
        g.setColour (theme::colour::borderStrong);
        g.drawRoundedRectangle (area, 4.0f, 1.0f);
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto h = pointAt (e.position);
        if (h != hover)
        {
            hover = h;
            repaint();
        }
    }
    void mouseExit (const juce::MouseEvent&) override
    {
        hover = -1;
        repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto at = pointAt (e.position);
        const auto removable = at > 0 && at < (int) curve.points.size() - 1 && curve.points.size() > 2;
        if (e.mods.isPopupMenu() || (e.mods.isAltDown() && at >= 0)) // a point: removed (FL: Alt+click too)
        {
            if (removable)
            {
                curve.points.erase (curve.points.begin() + at);
                hover = -1;
                commit();
            }
            else if (at < 0 && e.mods.isPopupMenu()) // round 165, FL: right-click adds a point, dragged while held
                dragging = addPointAt (e.position);
            return;
        }
        if (at >= 0)
        {
            dragging = at;
            return;
        }
        const auto seg = segmentAt (e.position.x);
        if (seg > 0 && e.mods.isAltDown())
        {
            curve.points[(std::size_t) seg].tension = 0.0f;
            curve.points[(std::size_t) seg].b15 = 2;
            commit();
            return;
        }
        if (seg > 0)
        {
            bending = seg;
            bendStart = curve.points[(std::size_t) seg].tension;
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto area = plot();
        if (dragging >= 0)
        {
            auto& p = curve.points[(std::size_t) dragging];
            const auto xMax = range();
            auto x = (double) ((e.position.x - area.getX()) / area.getWidth()) * xMax;
            const auto lo = dragging == 0 ? 0.0 : curve.points[(std::size_t) dragging - 1].x;
            const auto hi = dragging + 1 < (int) curve.points.size() ? curve.points[(std::size_t) dragging + 1].x : (fixedXMax > 0.0 ? fixedXMax : 1.0e4);
            p.x = dragging == 0 ? 0.0 : std::clamp (x, lo, hi);
            p.y = std::clamp ((double) ((area.getBottom() - e.position.y) / area.getHeight()), 0.0, 1.0);
            if (e.mods.isShiftDown()) // (snap the level to 1/8)
                p.y = std::round (p.y * 8.0) / 8.0;
            commit();
        }
        else if (bending > 0)
        {
            auto& p = curve.points[(std::size_t) bending];
            const auto rising = p.y >= curve.points[(std::size_t) bending - 1].y;
            const auto dy = (float) -e.getDistanceFromDragStartY() / 120.0f;
            p.tension = std::clamp (bendStart + (rising ? -dy : dy), -1.0f, 1.0f);
            p.b15 = p.tension == 0.0f ? 2 : p.tension > 0.0f ? 1 : 0xff;
            commit();
        }
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        dragging = bending = -1;
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (pointAt (e.position) < 0)
            addPointAt (e.position);
    }

    // a new point at the mouse; its index (−1: before the first point)
    int addPointAt (juce::Point<float> position)
    {
        const auto area = plot();
        const auto x = (double) ((position.x - area.getX()) / area.getWidth()) * range();
        const auto y = std::clamp ((double) ((area.getBottom() - position.y) / area.getHeight()), 0.0, 1.0);
        auto at = curve.points.begin();
        while (at != curve.points.end() && at->x <= x)
            ++at;
        if (at == curve.points.begin())
            return -1;
        const auto index = (int) (at - curve.points.begin());
        curve.points.insert (at, vfx::MapCurve::Point { x, y });
        commit();
        return index;
    }

private:
    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced (2.0f, 2.0f); }
    double range() const
    {
        if (fixedXMax > 0.0)
            return fixedXMax;
        const auto last = curve.points.empty() ? 1.0 : curve.points.back().x;
        return std::max (1.0, std::ceil (last * 1.25 * 4.0) / 4.0);
    }
    juce::Point<float> toScreen (const vfx::MapCurve::Point& p) const
    {
        const auto area = plot();
        return { area.getX() + (float) (p.x / range()) * area.getWidth(), area.getBottom() - (float) p.y * area.getHeight() };
    }
    int pointAt (juce::Point<float> at) const
    {
        for (int i = (int) curve.points.size() - 1; i >= 0; --i)
            if (toScreen (curve.points[(std::size_t) i]).getDistanceFrom (at) < 8.0f)
                return i;
        return -1;
    }
    int segmentAt (float sx) const
    {
        for (int i = 1; i < (int) curve.points.size(); ++i)
            if (sx >= toScreen (curve.points[(std::size_t) i - 1]).x && sx < toScreen (curve.points[(std::size_t) i]).x)
                return i;
        return -1;
    }
    void stroke (juce::Graphics& g, const vfx::MapCurve& c, juce::Colour col, float width, bool fill) const
    {
        if (c.points.empty())
            return;
        const auto area = plot();
        const auto xMax = range();
        juce::Path path;
        const auto steps = (int) area.getWidth() / 2;
        for (int k = 0; k <= steps; ++k)
        {
            const auto x = xMax * k / steps;
            const juce::Point<float> p (area.getX() + area.getWidth() * (float) k / (float) steps, area.getBottom() - (float) c.at (x) * area.getHeight());
            if (k == 0)
                path.startNewSubPath (p);
            else
                path.lineTo (p);
        }
        if (fill)
        {
            juce::Path under (path);
            under.lineTo (area.getBottomRight());
            under.lineTo (area.getBottomLeft());
            under.closeSubPath();
            g.setColour (col.withAlpha (0.12f));
            g.fillPath (under);
        }
        g.setColour (col);
        g.strokePath (path, juce::PathStrokeType (width));
    }
    void commit()
    {
        repaint();
        if (onChange)
            onChange (curve);
    }

    vfx::MapCurve curve;
    int hover = -1, dragging = -1, bending = -1;
    float bendStart = 0.0f;
};

// ---------------------------------------------------------------------------------------------------------------
// VFX Keyboard Splitter: the zones, a page per map (keyboard, velocity), the current zone's map over the others

juce::Colour zoneColour (int z)
{
    return juce::Colour::fromHSV (std::fmod ((float) z * 2.5f / 16.0f, 1.0f), 0.62f, 0.95f, 1.0f);
}

class KeyboardSplitterBody final : public Body, private juce::Timer
{
public:
    using S = vfx::KeyboardSplitterSettings;

    ~KeyboardSplitterBody() override { setMapping (false); }

    KeyboardSplitterBody()
    {
        // FL's Manual mapping: press the button, then play the first key of each zone from low to high
        manual.setButtonText (tr ("Manual mapping"));
        manual.setClickingTogglesState (true);
        manual.setColour (juce::TextButton::buttonOnColourId, theme::colour::accent);
        ui::setHint (manual, tr ("Manual mapping: play the first key of zone 2, then of zone 3… from low to high; the notes are taken, "
                                 "not played. Click again to end (the last zone runs to the top)"));
        manual.onClick = [this] { manual.getToggleState() ? startMapping() : finishMapping(); };
        addAndMakeVisible (manual);
        mappingHint.setFont (theme::font (theme::type::small));
        mappingHint.setColour (juce::Label::textColourId, theme::colour::textSecondary);
        addAndMakeVisible (mappingHint);
        for (int z = 0; z < 16; ++z)
        {
            auto& b = zoneButtons[(std::size_t) z];
            b.setButtonText (juce::String (z + 1));
            b.setClickingTogglesState (false);
            b.onClick = [this, z] {
                zone = z;
                refreshControls();
            };
            addAndMakeVisible (b);
        }
        for (int p = 0; p < 2; ++p)
        {
            auto& b = pages[(std::size_t) p];
            b.setButtonText (p == 0 ? tr ("Keyboard") : tr ("Velocity"));
            b.setClickingTogglesState (false);
            b.setColour (juce::TextButton::buttonOnColourId, theme::colour::accentMuted);
            b.onClick = [this, p] { change ([p] (S& st) { st.page = p; }); };
            addAndMakeVisible (b);
        }
        name.setTextToShowWhenEmpty (tr ("Zone {0}", { "1" }), theme::colour::textDisabled);
        name.onReturnKey = name.onFocusLost = [this] {
            change ([z = zone, text = name.getText().trim().toStdString()] (S& st) { st.zones[(std::size_t) z].name = text; });
        };
        ui::setHint (name, tr ("The zone's name (its output's name in the Patcher)"));
        addAndMakeVisible (name);
        flag.onClick = [this] {
            change ([z = zone, on = flag.getToggleState()] (S& st) {
                auto& zn = st.zones[(std::size_t) z];
                (st.page == 0 ? zn.random : zn.absolute) = on;
            });
        };
        addAndMakeVisible (flag);
        transpose.caption = tr ("Transpose");
        addAndMakeVisible (transpose);
        for (auto [label, make] : std::initializer_list<std::pair<const char*, int>> { { TR_NOOP ("Whole keyboard"), 0 }, { TR_NOOP ("Clear"), 1 } })
        {
            auto* b = make == 0 ? &whole : &clear;
            b->setButtonText (tr (label));
            b->onClick = [this, make = make] {
                change ([z = zone, make] (S& st) {
                    auto& curve = st.page == 0 ? st.zones[(std::size_t) z].keyboard : st.zones[(std::size_t) z].velocity;
                    curve = vfx::MapCurve::flat (make == 0 ? 1.0 : (st.page == 0 ? 0.0 : 1.0));
                });
            };
            addAndMakeVisible (b);
        }
        ui::setHint (whole, tr ("The whole range at full level"));
        ui::setHint (clear, tr ("Back to the map's default (the zone is off when both maps are)"));
        editor.fixedXMax = 1.0;
        editor.onChange = [this] (const vfx::MapCurve& c) {
            change ([z = zone, c] (S& st) { (st.page == 0 ? st.zones[(std::size_t) z].keyboard : st.zones[(std::size_t) z].velocity) = c; });
        };
        editor.drawGrid = [this] (juce::Graphics& g, juce::Rectangle<float> area, double) {
            g.setFont (theme::font (theme::type::caption));
            if (settings.page == 0) // octaves: C0 … C10 (x = key / 132)
                for (int key = 0; key <= 132; key += 12)
                {
                    const auto x = area.getX() + area.getWidth() * (float) key / 132.0f;
                    g.setColour (theme::colour::border);
                    g.drawVerticalLine ((int) x, area.getY(), area.getBottom());
                    g.setColour (theme::colour::textSecondary);
                    if (key < 132)
                        g.drawText ("C" + juce::String (key / 12), juce::Rectangle<float> (x + 3.0f, area.getBottom() - 16.0f, 40.0f, 14.0f), juce::Justification::centredLeft);
                }
            else
                for (int q = 1; q < 4; ++q)
                {
                    g.setColour (theme::colour::border);
                    g.drawVerticalLine ((int) (area.getX() + area.getWidth() * (float) q / 4.0f), area.getY(), area.getBottom());
                }
            for (int q = 1; q < 4; ++q)
            {
                g.setColour (theme::colour::border.withAlpha (0.5f));
                g.drawHorizontalLine ((int) (area.getY() + area.getHeight() * (float) q / 4.0f), area.getX(), area.getRight());
            }
        };
        addAndMakeVisible (editor);
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        settings = vfx::parseKeyboardSplitter (fl).value_or (vfx::defaultKeyboardSplitter());
        refreshControls();
    }

    int preferredHeight() const override { return 436; }
    int preferredWidth() const override { return 860; }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12, 6);
        auto bottom = area.removeFromBottom (32);
        manual.setBounds (bottom.removeFromRight (150).reduced (0, 2));
        bottom.removeFromRight (10);
        mappingHint.setBounds (bottom);
        area.removeFromBottom (6);
        auto top = area.removeFromTop (30);
        for (auto& b : zoneButtons)
            b.setBounds (top.removeFromLeft (30).reduced (1, 0));
        top.removeFromLeft (12);
        name.setBounds (top.removeFromLeft (150).reduced (0, 2));
        top.removeFromLeft (12);
        for (auto& b : pages)
            b.setBounds (top.removeFromLeft (84).reduced (1, 0));
        area.removeFromTop (6);
        auto row = area.removeFromTop (64);
        transpose.setBounds (row.removeFromLeft (70));
        row.removeFromLeft (10);
        flag.setBounds (row.removeFromLeft (220).withSizeKeepingCentre (220, 24));
        clear.setBounds (row.removeFromRight (90).withSizeKeepingCentre (90, 26));
        row.removeFromRight (6);
        whole.setBounds (row.removeFromRight (130).withSizeKeepingCentre (130, 26));
        area.removeFromTop (6);
        editor.setBounds (area);
    }

private:
    void setMapping (bool on)
    {
        std::shared_ptr<Instrument> keep;
        if (auto* m = monitor (keep))
        {
            m->mapping = on;
            vfx::Monitor::Item drop[64];
            if (on)
                while (m->pop (drop, 64) > 0) {} // (what came before)
        }
    }

    void startMapping()
    {
        vfx::beginManualMapping (mapping);
        zone = 0;
        setMapping (true);
        if (settings.page != 0)
            change ([] (S& st) { st.page = 0; });
        startTimerHz (30);
        refreshControls();
    }

    void finishMapping()
    {
        stopTimer();
        setMapping (false);
        if (mapping.on)
        {
            auto st = settings;
            vfx::endManualMapping (st, mapping);
            change ([st] (S& s) { s = st; });
        }
        manual.setToggleState (false, juce::dontSendNotification);
        refreshControls();
    }

    // the keys played while mapping (the processor takes them and shows them here)
    void timerCallback() override
    {
        std::shared_ptr<Instrument> keep;
        auto* m = monitor (keep);
        if (m == nullptr)
            return;
        m->mapping = true; // (a rebuilt processor: it maps too)
        vfx::Monitor::Item items[64];
        auto st = settings;
        auto changed = false;
        for (int n; (n = m->pop (items, 64)) > 0;)
            for (int k = 0; k < n && mapping.on; ++k)
                changed = vfx::manualMapKey (st, mapping, (int) std::lround (items[k].in)) || changed;
        if (changed)
        {
            zone = std::clamp (mapping.on ? mapping.zone : 15, 0, 15);
            change ([st] (S& s) { s = st; });
        }
        if (! mapping.on) // (the 16th zone started: done)
            finishMapping();
    }

    void refreshControls()
    {
        if (mapping.on)
            mappingHint.setText (tr ("Play the first key of zone {0} (from low to high)", { juce::String (mapping.zone + 2) }), juce::dontSendNotification);
        else
            mappingHint.setText ({}, juce::dontSendNotification);
        const auto& z = settings.zones[(std::size_t) zone];
        for (int k = 0; k < 16; ++k)
        {
            auto& b = zoneButtons[(std::size_t) k];
            const auto active = settings.zones[(std::size_t) k].active();
            b.setColour (juce::TextButton::buttonColourId, active ? zoneColour (k).withAlpha (0.55f) : theme::colour::bg3);
            b.setColour (juce::TextButton::buttonOnColourId, zoneColour (k));
            b.setColour (juce::TextButton::textColourOffId, active ? theme::colour::textPrimary : theme::colour::textDisabled);
            b.setToggleState (k == zone, juce::dontSendNotification);
        }
        for (int p = 0; p < 2; ++p)
            pages[(std::size_t) p].setToggleState (p == settings.page, juce::dontSendNotification);
        if (! name.hasKeyboardFocus (true))
            name.setText (juce::String::fromUTF8 (z.name.c_str()), juce::dontSendNotification);
        name.setTextToShowWhenEmpty (tr ("Zone {0}", { juce::String (zone + 1) }), theme::colour::textDisabled);
        const auto keyboard = settings.page == 0;
        flag.setButtonText (keyboard ? tr ("Random (the map is a probability)") : tr ("Absolute (the map sets the volume)"));
        ui::setHint (flag, keyboard ? tr ("Random: each note goes to one of the random zones, picked by their keyboard maps")
                                    : tr ("Absolute: the velocity map gives the volume instead of scaling the note's"));
        flag.setToggleState (keyboard ? z.random : z.absolute, juce::dontSendNotification);
        transpose.setVisible (keyboard);
        editor.colour = zoneColour (zone);
        editor.behind.clear();
        for (int k = 0; k < 16; ++k)
            if (k != zone && settings.zones[(std::size_t) k].active())
                editor.behind.emplace_back (keyboard ? settings.zones[(std::size_t) k].keyboard : settings.zones[(std::size_t) k].velocity, zoneColour (k));
        editor.setCurve (keyboard ? z.keyboard : z.velocity);
        transpose.repaint();
        repaint();
    }

    void change (std::function<void (S&)> f)
    {
        if (edit)
            edit ([f] (std::vector<std::uint8_t>& fl) {
                auto s = vfx::parseKeyboardSplitter (fl).value_or (vfx::defaultKeyboardSplitter());
                f (s);
                fl = vfx::writeKeyboardSplitter (s);
            });
    }

    S settings = vfx::defaultKeyboardSplitter();
    int zone = 0;
    vfx::SplitterMapping mapping;
    juce::TextButton manual;
    juce::Label mappingHint;
    std::array<juce::TextButton, 16> zoneButtons;
    std::array<juce::TextButton, 2> pages;
    juce::TextEditor name;
    juce::ToggleButton flag;
    juce::TextButton whole, clear;
    Knob transpose { intSpec (tr ("Transpose (semitones)"), -48, 48, 0, [] (double v) { return (v > 0 ? "+" : "") + juce::String ((int) std::lround (v)); }),
                     [this] { return (double) settings.zones[(std::size_t) zone].transpose; },
                     [this] (double v) { change ([z = zone, v] (S& st) { st.zones[(std::size_t) z].transpose = (int) std::lround (v); }); } };
    CurveEditor editor;
};

// ---------------------------------------------------------------------------------------------------------------
// VFX Envelope: 16 articulators (each for a note colour and key range), 5 targets, an envelope and an LFO each

class EnvelopeBody final : public Body
{
public:
    using E = vfx::EnvelopeSettings;

    EnvelopeBody()
    {
        for (int g = 0; g < 16; ++g)
        {
            auto& b = articulatorButtons[(std::size_t) g];
            b.setButtonText (juce::String (g + 1));
            b.setClickingTogglesState (false);
            b.setColour (juce::TextButton::buttonOnColourId, theme::colour::accent);
            b.onClick = [this, g] { change ([g] (E& st) { st.shownArticulator = g; }); };
            ui::setHint (b, tr ("Articulator {0}", { juce::String (g + 1) }));
            addAndMakeVisible (b);
        }
        static const char* targetNames[] = { TR_NOOP ("Velocity"), TR_NOOP ("Pitch"), TR_NOOP ("Pan"), TR_NOOP ("Mod X"), TR_NOOP ("Mod Y") };
        for (int t = 0; t < 5; ++t)
        {
            auto& b = targets[(std::size_t) t];
            b.setButtonText (tr (targetNames[t]));
            b.setClickingTogglesState (false);
            b.setColour (juce::TextButton::buttonOnColourId, theme::colour::accentMuted);
            b.onClick = [this, t] { change ([t] (E& st) { st.shownTarget = t; }); };
            addAndMakeVisible (b);
        }
        for (int p = 0; p < 2; ++p)
        {
            auto& b = partTabs[(std::size_t) p];
            b.setButtonText (p == 0 ? tr ("Envelope") : tr ("LFO"));
            b.setClickingTogglesState (false);
            b.setColour (juce::TextButton::buttonOnColourId, theme::colour::accentMuted);
            b.onClick = [this, p] { change ([p] (E& st) { st.shownPart = p; }); };
            addAndMakeVisible (b);
        }
        for (int c = 0; c < 16; ++c)
            colour.addItem (tr ("Colour {0}", { juce::String (c + 1) }), c + 1);
        colour.onChange = [this] { changeArticulator ([c = colour.getSelectedId() - 1] (E::Articulator& a) { a.colour = std::max (0, c); }); };
        ui::setHint (colour, tr ("The note colour this articulator works on (the MIDI channel)"));
        addAndMakeVisible (colour);
        enable.setButtonText (tr ("Enable"));
        enable.onClick = [this] { change ([on = enable.getToggleState()] (E& st) { st.enabled = on; }); };
        ui::setHint (enable, tr ("Off: the notes pass unchanged"));
        addAndMakeVisible (enable);
        partOn.onClick = [this] {
            changePart ([lfo = settings.shownPart == 1, on = partOn.getToggleState()] (E::Part& p) { (lfo ? p.lfoAmp : p.envelope).footer[1] = on ? -1 : 0; });
        };
        addAndMakeVisible (partOn);
        tempo.setButtonText (tr ("Tempo"));
        tempo.onClick = [this] {
            changePart ([lfo = settings.shownPart == 1, on = tempo.getToggleState()] (E::Part& p) {
                auto& f = (lfo ? p.lfoAmp : p.envelope).footer[0];
                f = on ? (f | 1) : (f & ~1);
            });
        };
        ui::setHint (tempo, tr ("Tempo: the time in beats (else in seconds)"));
        addAndMakeVisible (tempo);
        for (auto* k : { &low, &high, &base, &envLevel, &lfoLevel, &attack, &decay, &sustain, &release, &speed, &lfoTension, &skew, &pulseWidth })
            addAndMakeVisible (k);
        low.caption = tr ("Low");
        high.caption = tr ("High");
        base.caption = tr ("Base");
        envLevel.caption = tr ("Env");
        lfoLevel.caption = tr ("LFO");
        attack.caption = tr ("Attack");
        decay.caption = tr ("Decay");
        sustain.caption = tr ("Sustain");
        release.caption = tr ("Release");
        speed.caption = tr ("Speed");
        lfoTension.caption = tr ("Tension");
        skew.caption = tr ("Skew");
        pulseWidth.caption = tr ("Pulse width");
        editor.onChange = [this] (const vfx::MapCurve& c) {
            changePart ([lfo = settings.shownPart == 1, c] (E::Part& p) {
                auto& curve = lfo ? p.lfoAmp : p.envelope;
                const auto footer = curve.footer;
                curve = c;
                curve.footer = footer;
                // the sustain / decay / loop points stay inside the curve
                for (const auto k : { 2, 3, 4 })
                    if (curve.footer[(std::size_t) k] >= (int) curve.points.size())
                        curve.footer[(std::size_t) k] = (int) curve.points.size() - 1;
            });
        };
        addAndMakeVisible (editor);
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        settings = vfx::parseEnvelope (fl).value_or (vfx::defaultEnvelope());
        const auto& a = articulator();
        const auto& p = part();
        for (int g = 0; g < 16; ++g)
        {
            const auto& ag = settings.articulators[(std::size_t) g];
            const auto used = std::any_of (ag.parts.begin(), ag.parts.end(), [] (const E::Part& q) { return q.lfoOn() || (q.envOn() && ! neutral (q)); });
            articulatorButtons[(std::size_t) g].setColour (juce::TextButton::textColourOffId, used ? theme::colour::textPrimary : theme::colour::textDisabled);
            articulatorButtons[(std::size_t) g].setToggleState (g == settings.shownArticulator, juce::dontSendNotification);
        }
        for (int t = 0; t < 5; ++t)
        {
            const auto& q = a.parts[(std::size_t) t];
            targets[(std::size_t) t].setToggleState (t == settings.shownTarget, juce::dontSendNotification);
            targets[(std::size_t) t].setColour (juce::TextButton::textColourOffId,
                                                q.lfoOn() || (q.envOn() && ! neutral (q)) ? theme::colour::accent : theme::colour::textPrimary);
        }
        for (int k = 0; k < 2; ++k)
            partTabs[(std::size_t) k].setToggleState (k == settings.shownPart, juce::dontSendNotification);
        colour.setSelectedId (a.colour + 1, juce::dontSendNotification);
        enable.setToggleState (settings.enabled, juce::dontSendNotification);
        const auto lfo = settings.shownPart == 1;
        const auto& curve = lfo ? p.lfoAmp : p.envelope;
        partOn.setButtonText (lfo ? tr ("LFO on") : tr ("Envelope on"));
        partOn.setToggleState (lfo ? p.lfoOn() : p.envOn(), juce::dontSendNotification);
        tempo.setToggleState ((curve.footer[0] & 1) != 0, juce::dontSendNotification);
        for (auto* k : { &attack, &decay, &sustain, &release })
            k->setVisible (! lfo);
        for (auto* k : { &speed, &lfoTension, &skew, &pulseWidth })
            k->setVisible (lfo);
        editor.bipolar = lfo || settings.shownTarget != E::velocity;
        editor.sustainPoint = curve.footer[4];
        editor.setCurve (curve);
        for (auto* c : getChildren())
            if (dynamic_cast<Knob*> (c) != nullptr)
                c->repaint();
        repaint();
    }

    int preferredHeight() const override { return 470; }
    int preferredWidth() const override { return 860; }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12, 6);
        auto top = area.removeFromTop (30);
        for (auto& b : articulatorButtons)
            b.setBounds (top.removeFromLeft (28).reduced (1, 0));
        top.removeFromLeft (14);
        for (auto& b : targets)
            b.setBounds (top.removeFromLeft (72).reduced (1, 0));
        enable.setBounds (top.removeFromRight (90));
        area.removeFromTop (8);
        auto row = area.removeFromTop (70);
        auto left = row.removeFromLeft (130);
        colour.setBounds (left.removeFromTop (26));
        for (auto* k : { &low, &high })
            k->setBounds (row.removeFromLeft (62));
        row.removeFromLeft (14);
        for (auto* k : { &base, &envLevel, &lfoLevel })
            k->setBounds (row.removeFromLeft (62));
        area.removeFromTop (8);
        auto parts = area.removeFromTop (28);
        for (auto& b : partTabs)
            b.setBounds (parts.removeFromLeft (100).reduced (1, 0));
        parts.removeFromLeft (14);
        partOn.setBounds (parts.removeFromLeft (140));
        tempo.setBounds (parts.removeFromLeft (90));
        area.removeFromTop (6);
        auto knobs = area.removeFromBottom (70);
        for (auto* k : { &attack, &decay, &sustain, &release })
            k->setBounds (knobs.withWidth (62).translated ((int) (k == &attack ? 0 : k == &decay ? 1 : k == &sustain ? 2 : 3) * 66, 0));
        for (auto* k : { &speed, &lfoTension, &skew, &pulseWidth })
            k->setBounds (knobs.withWidth (62).translated ((int) (k == &speed ? 0 : k == &lfoTension ? 1 : k == &skew ? 2 : 3) * 66, 0));
        area.removeFromBottom (22); // (the help line)
        editor.setBounds (area);
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (theme::colour::textSecondary);
        g.setFont (theme::font (theme::type::caption));
        const auto& p = part();
        const auto lfo = settings.shownPart == 1;
        const auto unit = ((lfo ? p.lfoAmp : p.envelope).footer[0] & 1) != 0 ? tr ("beats") : tr ("seconds");
        g.drawText (tr ("Time in {0}. Drag a point, right-click or double-click to add one, right-click it to remove it, drag a segment to bend it.", { unit }),
                    editor.getBounds().translated (0, editor.getHeight() + 2).withHeight (14), juce::Justification::centredLeft);
    }

private:
    static bool neutral (const E::Part& p)
    {
        return std::all_of (p.envelope.points.begin(), p.envelope.points.end(), [] (const vfx::MapCurve::Point& q) { return std::abs (q.y - 0.5) < 1e-6; })
               && std::abs (p.base - 0.5f) < 1e-6f;
    }
    const E::Articulator& articulator() const { return settings.articulators[(std::size_t) settings.shownArticulator]; }
    const E::Part& part() const { return articulator().parts[(std::size_t) settings.shownTarget]; }

    void change (std::function<void (E&)> f)
    {
        if (edit)
            edit ([f] (std::vector<std::uint8_t>& fl) {
                auto s = vfx::parseEnvelope (fl).value_or (vfx::defaultEnvelope());
                f (s);
                fl = vfx::writeEnvelope (s);
            });
    }
    void changeArticulator (std::function<void (E::Articulator&)> f)
    {
        change ([f] (E& st) { f (st.articulators[(std::size_t) st.shownArticulator]); });
    }
    void changePart (std::function<void (E::Part&)> f)
    {
        change ([f] (E& st) { f (st.articulators[(std::size_t) st.shownArticulator].parts[(std::size_t) st.shownTarget]); });
    }
    Knob partKnob (const juce::String& hint, int lo, int hi, int def, std::function<int& (E::Part&)> field, std::function<juce::String (double)> text = nullptr)
    {
        return Knob (intSpec (hint, lo, hi, def, std::move (text)),
                     [this, field] { auto p = part(); return (double) field (p); },
                     [this, field] (double v) { changePart ([field, v] (E::Part& p) { field (p) = (int) std::lround (v); }); });
    }
    Knob levelKnob (const juce::String& hint, int lo, int hi, int def, float E::Part::*field)
    {
        return Knob (intSpec (hint, lo, hi, def, [lo] (double v) { return lo < 0 ? juce::String (v / 2.56, 0) + "%" : juce::String (v / 2.56, 0) + "%"; }),
                     [this, field] { return (double) std::lround (part().*field * 256.0f); },
                     [this, field] (double v) { changePart ([field, v] (E::Part& p) { p.*field = (float) (v / 256.0); }); });
    }
    static juce::String keyText (double v)
    {
        const auto k = (int) std::lround (v) - 1; // (FL stores the key + 1)
        return k < 0 ? juce::String ("-") : pitchClassName (k % 12) + juce::String (k / 12 - 1); // (LYNX's names: 60 = C4)
    }

    E settings = vfx::defaultEnvelope();
    std::array<juce::TextButton, 16> articulatorButtons;
    std::array<juce::TextButton, 5> targets;
    std::array<juce::TextButton, 2> partTabs;
    juce::ComboBox colour;
    juce::ToggleButton enable, partOn, tempo;
    Knob low { intSpec (tr ("Low key: the lowest note this articulator works on"), 0, 132, 0, keyText),
               [this] { return (double) articulator().low; },
               [this] (double v) { changeArticulator ([v] (E::Articulator& a) { a.low = (int) std::lround (v); a.high = std::max (a.high, a.low); }); } };
    Knob high { intSpec (tr ("High key: the highest note this articulator works on"), 0, 132, 132, keyText),
                [this] { return (double) articulator().high; },
                [this] (double v) { changeArticulator ([v] (E::Articulator& a) { a.high = (int) std::lround (v); a.low = std::min (a.low, a.high); }); } };
    Knob base = levelKnob (tr ("Base level"), 0, 256, 128, &E::Part::base);
    Knob envLevel = levelKnob (tr ("Envelope level"), -256, 256, 256, &E::Part::env);
    Knob lfoLevel = levelKnob (tr ("LFO level"), -256, 256, 256, &E::Part::lfo);
    Knob attack = partKnob (tr ("Attack: scales the time up to the decay point"), 0, 256, 128, [] (E::Part& p) -> int& { return p.adsr[0]; });
    Knob decay = partKnob (tr ("Decay: scales the time up to the sustain point"), 0, 256, 128, [] (E::Part& p) -> int& { return p.adsr[1]; });
    Knob sustain = partKnob (tr ("Sustain: raises or lowers the sustain level"), -256, 256, 0, [] (E::Part& p) -> int& { return p.adsr[2]; });
    Knob release = partKnob (tr ("Release: scales the time after the sustain point"), 0, 256, 128, [] (E::Part& p) -> int& { return p.adsr[3]; });
    Knob speed = partKnob (tr ("LFO speed"), 0, 65536, 40898, [] (E::Part& p) -> int& { return p.speed; }, [] (double v) {
        const auto rate = (std::pow (10001.0, v / 65536.0) - 1.0) / 625.0;
        return juce::String (rate, rate < 1.0 ? 2 : 1);
    });
    Knob lfoTension = partKnob (tr ("LFO tension"), -128, 128, 0, [] (E::Part& p) -> int& { return p.tension; });
    Knob skew = partKnob (tr ("LFO skew"), -128, 128, 0, [] (E::Part& p) -> int& { return p.skew; });
    Knob pulseWidth = partKnob (tr ("LFO pulse width"), -128, 128, 0, [] (E::Part& p) -> int& { return p.pulseWidth; });
    CurveEditor editor;
};

// ---------------------------------------------------------------------------------------------------------------
// VFX Sequencer (FL's layout, LYNX's look): the sequence on top, a big grid that edits the chosen lane, the six lanes
// below (click one to edit it), the parameters on the right; 16 steps per page

class SequencerBody final : public Body
{
public:
    using S = vfx::SequencerSettings;
    enum Layer { noteSelect, velocity, octave, gate, stepType, scaleStep, layerCount };

    SequencerBody()
    {
        program.onClick = [this] { showProgramMenu(); };
        ui::setHint (program, tr ("The sequence (program) of the bank that plays; the bank keeps 128"));
        addAndMakeVisible (program);
        for (auto* b : { &prevProgram, &nextProgram, &dice, &shiftLeft, &shiftRight })
        {
            b->setWantsKeyboardFocus (false);
            addAndMakeVisible (b);
        }
        prevProgram.onClick = [this] { stepProgram (-1); };
        nextProgram.onClick = [this] { stepProgram (1); };
        dice.onClick = [this] {
            // a random sequence of those that differ from the first (the bank's empty slots are copies of it)
            std::vector<int> candidates;
            for (int p = 1; p < (int) settings.programs.size(); ++p)
                if (settings.programs[(std::size_t) p].lanes != settings.programs[0].lanes || settings.programs[(std::size_t) p].params != settings.programs[0].params)
                    candidates.push_back (p);
            if (! candidates.empty())
                change ([n = candidates[(std::size_t) juce::Random::getSystemRandom().nextInt ((int) candidates.size())]] (S& s) { s.set (S::currentProgram, n); });
        };
        ui::setHint (dice, tr ("A random sequence"));
        shiftLeft.onClick = [this] { change ([] (S& s) { vfx::shiftPattern (s, -1); }); };
        shiftRight.onClick = [this] { change ([] (S& s) { vfx::shiftPattern (s, 1); }); };
        ui::setHint (shiftLeft, tr ("Shift the pattern one step earlier"));
        ui::setHint (shiftRight, tr ("Shift the pattern one step later"));
        for (int p = 0; p < 4; ++p)
        {
            auto& b = pages[(std::size_t) p];
            b.setButtonText (juce::String (p + 1));
            b.setClickingTogglesState (false);
            b.setColour (juce::TextButton::buttonOnColourId, theme::colour::accentMuted);
            b.onClick = [this, p] { change ([p] (S& s) { s.set (S::page, p); }); };
            ui::setHint (b, tr ("Steps {0} to {1}", { juce::String (p * 16 + 1), juce::String (p * 16 + 16) }));
            addAndMakeVisible (b);
        }
        toggle (pageLock, tr ("Page lock"), S::pageLock, tr ("Plays only the page shown"));
        toggle (latch, tr ("Latch"), S::latch, tr ("Latch: the notes keep playing after the keys are released, until a new chord"));
        toggle (polyKeys, tr ("Poly"), S::polyKeys, tr ("Several keys per step (else one)"));
        toggle (polyOctave, tr ("Poly"), S::polyOctave, tr ("Several octaves per step (else one)"));
        toggle (gateLaneMode, tr ("Chan."), S::gateLaneMode, tr ("The gate lane sets each step's output channel instead of its length"));

        combo (arpMode, tr ("Mode"), S::arpMode, { tr ("Off"), tr ("On"), tr ("Thru"), tr ("On from 2 keys, else off"), tr ("On from 2 keys, else thru"),
                                                    tr ("On from 3 keys, else off"), tr ("On from 3 keys, else thru") });
        combo (programMode, tr ("Input"), S::programMode, { tr ("The held keys"), tr ("The fixed key") });
        // round 165c: FL's chains (sequences played one after the other) and incoming MIDI program changes
        {
            juce::StringArray chains { tr ("None") };
            for (int c = 0; c < 16; ++c)
                chains.add (tr ("Chain {0}", { juce::String (c + 1) }));
            combo (chain, tr ("Chain"), S::currentChain, chains);
            ui::setHint (chain, tr ("Chain: its sequences play one after the other, each for its length, then again"));
        }
        combo (programChange, tr ("Program change"), S::programChange, { tr ("Ignored"), tr ("Selects the sequence"), tr ("Passed on") });
        ui::setHint (programChange, tr ("An incoming MIDI program change: ignored, selects the sequence (0 = the first), or goes on to the "
                                        "instruments after it"));
        combo (order, tr ("Order"), S::order, { tr ("By pitch"), tr ("By pitch, descending"), tr ("As played"), tr ("As played, reversed"),
                                                 tr ("By velocity"), tr ("By velocity, descending"), tr ("Chord, normalized"), tr ("Chord, as played") });
        combo (missing, tr ("Missing keys"), S::missingKeys, { tr ("Not played"), tr ("Cyclic"), tr ("First key"), tr ("Last key"), tr ("Fixed key") });
        combo (missingOctave, tr ("Missing octave"), S::missingOctave, { tr ("Same"), "-1", "+1" });
        combo (quantize, tr ("Input quantize"), S::inputQuantize, { tr ("None"), "1/16", "1/12", "1/8", "1/6", "1/4", "1/2", tr ("1 bar"), tr ("2 bars") });
        combo (sync, tr ("Step"), S::sync, { "1/64", "1/48", "1/32", "1/24", "1/16", "1/12", "1/8", "1/6", "1/4", "3/64", "3/32", "3/16", "3/8" });
        combo (restart, tr ("Restart on"), S::restartOn, { tr ("Beat"), tr ("Key"), tr ("First key"), tr ("Play") });
        combo (velocityMode, tr ("Velocity"), S::velocityMode, { tr ("From the lane"), tr ("From the keys"), tr ("Keys + lane") });
        juce::StringArray keysList { tr ("Off"), tr ("Detect") };
        for (int k = 0; k < 12; ++k)
            keysList.add (pitchClassName (k));
        combo (forceKey, tr ("Scale key"), S::forceKey, keysList);
        combo (forceScale, tr ("Scale"), S::forceScale, { tr ("Chromatic"), tr ("Detect"), tr ("Major"), tr ("Minor"), tr ("Harmonic minor"), tr ("Melodic minor"),
                                                          tr ("Pentatonic major"), tr ("Pentatonic minor"), tr ("Pentatonic neutral"), tr ("Blues"),
                                                          tr ("Dorian"), tr ("Phrygian"), tr ("Lydian"), tr ("Mixolydian"), tr ("Locrian") });
        combo (forceMode, tr ("Scale mode"), S::forceMode, { tr ("All notes"), tr ("Scale steps only") });
        ui::setHint (arpMode, tr ("Mode: Thru passes the notes (transposed); the auto modes play only while enough keys are held"));
        ui::setHint (order, tr ("Order: how the held keys are numbered N1, N2…"));
        ui::setHint (missing, tr ("What the steps of a key that is not held play"));
        ui::setHint (restart, tr ("Where the sequence starts: on the song's beats, at each new key, at the first key, at play"));
        ui::setHint (forceKey, tr ("Scale key: Detect takes the held chord's root"));
        ui::setHint (forceScale, tr ("Scale: the notes snap to it and the scale-step lane moves along it"));
        ui::setHint (quantize, tr ("Input quantize: chord changes wait for this grid"));

        auto percent = [] (double v) { return juce::String ((int) v) + " %"; };
        auto key = [] (double v) { return keyName ((int) v); };
        auto signedValue = [] (double v) { return v > 0 ? "+" + juce::String ((int) v) : juce::String ((int) v); };
        box (steps, tr ("Steps"), S::steps);
        box (gatePercent, tr ("Gate"), S::gate, percent);
        box (swing, tr ("Swing"), S::swing, signedValue);
        box (fixedKey, tr ("Fixed key"), S::fixedKey, key);
        box (smartBend, tr ("Smart bend"), S::smartBend, signedValue);
        box (transpose, tr ("Transpose"), S::transposeSemitones, signedValue);
        box (octaves, tr ("Octave"), S::transposeOctaves, signedValue);
        box (randomVelocity, tr ("Rand. vel."), S::randomVelocity, percent);
        box (randomGate, tr ("Rand. gate"), S::randomGate, percent);
        box (randomStart, tr ("Rand. start"), S::randomStart, percent);
        box (outLow, tr ("Out low"), S::outputLow, key);
        box (outHigh, tr ("Out high"), S::outputHigh, key);

        static const char* laneNames[] = { TR_NOOP ("Note select"), TR_NOOP ("Velocity"), TR_NOOP ("Octave"), TR_NOOP ("Gate"), TR_NOOP ("Step type"), TR_NOOP ("Scale step") };
        for (int l = 0; l < layerCount; ++l)
        {
            auto& b = laneButtons[(std::size_t) l];
            b.setButtonText (tr (laneNames[l]));
            b.setClickingTogglesState (false);
            b.setColour (juce::TextButton::buttonOnColourId, theme::colour::accentMuted);
            b.onClick = [this, l] { showLayer (l); };
            ui::setHint (b, tr ("Edit this lane in the grid above"));
            addAndMakeVisible (b);
        }
        grid.owner = this;
        addAndMakeVisible (grid);
        for (int l = 0; l < layerCount; ++l)
        {
            auto& r = rows[(std::size_t) l];
            r.owner = this;
            r.layer = l;
            addAndMakeVisible (r);
        }
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        settings = vfx::parseSequencer (fl).value_or (vfx::defaultSequencer());
        program.setButtonText (juce::String (settings.program()).paddedLeft ('0', 3) + ". " + juce::String (settings.current().nameText()));
        for (int k = 0; k < 4; ++k)
            pages[(std::size_t) k].setToggleState (k == settings.get (S::page), juce::dontSendNotification);
        for (int k = 0; k < layerCount; ++k)
            laneButtons[(std::size_t) k].setToggleState (k == shown, juce::dontSendNotification);
        for (auto& [b, param] : toggles)
            b->setToggleState (settings.get (param) != 0, juce::dontSendNotification);
        for (int c = 0; c < 16; ++c) // (the chains' names, those of FL's bank: "Armin van Buuren Communication"…)
        {
            const auto name = (std::size_t) c < settings.chains.size() ? juce::String (nameOf (settings.chains[(std::size_t) c].name)).trim() : juce::String();
            const auto used = (std::size_t) c < settings.chains.size()
                              && std::any_of (settings.chains[(std::size_t) c].slots.begin(), settings.chains[(std::size_t) c].slots.end(), [] (std::int8_t p) { return p >= 0; });
            chain.changeItemText (c + 2, juce::String (c + 1).paddedLeft ('0', 2) + ". " + (name.isEmpty() ? tr ("Chain {0}", { juce::String (c + 1) }) : name)
                                             + (used ? juce::String() : " (" + tr ("empty") + ")"));
        }
        for (auto& [c, param] : combos)
            c->setSelectedItemIndex (settings.get (param) - S::minimum (param), juce::dontSendNotification);
        for (auto& b : boxes)
            b->repaint();
        grid.repaint();
        for (auto& r : rows)
            r.repaint();
        repaint();
    }

    int preferredWidth() const override { return 1080; }
    int preferredHeight() const override { return 470; }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12, 4);
        auto right = area.removeFromRight (336);
        area.removeFromRight (14);

        auto top = area.removeFromTop (28);
        prevProgram.setBounds (top.removeFromLeft (24));
        program.setBounds (top.removeFromLeft (250));
        nextProgram.setBounds (top.removeFromLeft (24));
        top.removeFromLeft (4);
        dice.setBounds (top.removeFromLeft (28));
        top.removeFromLeft (10);
        latch.setBounds (top.removeFromLeft (70));
        shiftRight.setBounds (top.removeFromRight (28));
        shiftLeft.setBounds (top.removeFromRight (28));
        top.removeFromRight (8);
        pageLock.setBounds (top.removeFromRight (96));
        for (int k = 3; k >= 0; --k)
            pages[(std::size_t) k].setBounds (top.removeFromRight (28).reduced (1, 0));
        area.removeFromTop (8);

        auto lanes = area.removeFromBottom (layerCount * 24);
        for (int l = 0; l < layerCount; ++l)
        {
            auto row = lanes.removeFromTop (24).reduced (0, 1);
            auto label = row.removeFromLeft (Grid::labelWidth).withTrimmedRight (4);
            laneButtons[(std::size_t) l].setBounds (label.removeFromLeft (74));
            if (l == noteSelect)
                polyKeys.setBounds (label.reduced (2, 0));
            if (l == octave)
                polyOctave.setBounds (label.reduced (2, 0));
            if (l == gate)
                gateLaneMode.setBounds (label.reduced (2, 0));
            rows[(std::size_t) l].setBounds (row);
        }
        area.removeFromBottom (8);
        grid.setBounds (area);

        // the parameters: four sections, three controls a row
        int y = right.getY();
        auto section = [&] (int index, std::initializer_list<juce::Component*> items) {
            sectionTops[(std::size_t) index] = y;
            y += 20;
            int column = 0;
            for (auto* c : items)
            {
                const auto x = right.getX() + column * 112;
                c->setBounds (x + 2, y + 15, 106, 22);
                if (dynamic_cast<Knob*> (c) != nullptr)
                    c->setBounds (x + 2, y, 106, 37);
                if (++column == 3)
                {
                    column = 0;
                    y += 40;
                }
            }
            if (column != 0)
                y += 40;
            y += 4;
        };
        section (0, { &arpMode, &programMode, &velocityMode, &chain, &programChange });
        section (1, { &order, &missing, &missingOctave, &quantize, smartBend.get(), fixedKey.get() });
        section (2, { steps.get(), &sync, gatePercent.get(), swing.get(), &restart, &forceMode, &forceKey, &forceScale });
        section (3, { transpose.get(), octaves.get(), randomVelocity.get(), randomGate.get(), randomStart.get(), outLow.get(), outHigh.get() });
        sectionTops[4] = y;
    }

    void paint (juce::Graphics& g) override
    {
        static const char* titles[] = { TR_NOOP ("Mode"), TR_NOOP ("Input"), TR_NOOP ("Arpeggiator"), TR_NOOP ("Output") };
        const auto x = getLocalBounds().reduced (12, 4).getRight() - 336;
        for (int k = 0; k < 4; ++k)
        {
            const auto y = sectionTops[(std::size_t) k];
            g.setColour (theme::colour::bg3);
            g.fillRoundedRectangle (juce::Rectangle<float> ((float) x - 6.0f, (float) y, 342.0f, (float) (sectionTops[(std::size_t) k + 1] - y - 4)), 4.0f);
            g.setColour (theme::colour::accent);
            g.setFont (theme::font (theme::type::caption, true));
            g.drawText (theme::caps (tr (titles[k])), x, y + 2, 200, 16, juce::Justification::centredLeft);
        }
        g.setFont (theme::font (theme::type::caption));
        g.setColour (theme::colour::textSecondary);
        for (auto& [c, param] : combos)
            g.drawText (c->getName(), c->getBounds().translated (0, -15).withHeight (14), juce::Justification::centredLeft);
    }

    // lane values as text and colour (the big grid's labels and the lane rows)
    juce::String text (int layer, int step) const
    {
        const auto& p = settings.current();
        const auto v = (int) p.lanes[(std::size_t) laneOf (layer)][(std::size_t) step];
        switch (layer)
        {
            case noteSelect:
            {
                static const char* names[] = { "F", "R", "N1", "N2", "N3", "N4", "N5" };
                juce::String s;
                for (int bit = 0; bit < 7; ++bit)
                    if (v & (1 << bit))
                        s << (s.isEmpty() ? "" : "+") << names[bit];
                return s.isEmpty() ? "-" : s;
            }
            case octave:
            {
                juce::String s;
                for (int bit = 0; bit < 7; ++bit)
                    if (v & (1 << bit))
                        s << (s.isEmpty() ? "" : ",") << (bit == 3 ? juce::String ("-") : bit > 3 ? "+" + juce::String (bit - 3) : juce::String (bit - 3));
                return s.isEmpty() ? juce::String ("x") : s;
            }
            case gate:
            {
                if (settings.get (S::gateLaneMode) != 0)
                    return v == 0 ? juce::String ("-") : juce::String (v);
                static const char* names[] = { "1/8", "1/4", "1/2", "-", "2x", "4x", "8x", "16x", "32x" };
                return names[juce::jlimit (0, 8, v + 3)];
            }
            case stepType:
            {
                static const char* names[] = { "Off", "Nrm", "Rst", "Tie", "Chr", "Rnd" };
                return names[juce::jlimit (0, 5, v)];
            }
            case scaleStep: return v == 0 ? juce::String ("-") : (v > 0 ? "+" : "") + juce::String (v);
            default: return juce::String (v);
        }
    }

    static juce::Colour laneColour (int layer)
    {
        static const juce::uint32 colours[] = { 0xffe5383b, 0xff59c27a, 0xffe8894a, 0xff4cb8d8, 0xff3fbf86, 0xffd9b443 };
        return juce::Colour (colours[juce::jlimit (0, 5, layer)]);
    }

    static int laneOf (int layer)
    {
        static const int lanes[] = { S::keySelect, S::velocity, S::octave, S::gateStep, S::stepType, S::scaleStep };
        return lanes[juce::jlimit (0, 5, layer)];
    }

    int firstStep() const { return settings.get (S::page) * 16; }

    // the big grid: rows for the bit / choice lanes, bars for velocity, scale step and channels
    struct Grid final : juce::Component
    {
        SequencerBody* owner = nullptr;
        static constexpr int labelWidth = 140;

        int layer() const { return owner->shown; }
        bool bars() const
        {
            return layer() == velocity || layer() == scaleStep || (layer() == gate && owner->settings.get (S::gateLaneMode) != 0);
        }
        int rows() const
        {
            switch (layer())
            {
                case noteSelect: case octave: return 7;
                case gate: return 9;
                case stepType: return 6;
                default: return 0;
            }
        }
        juce::String rowName (int row) const
        {
            switch (layer())
            {
                case noteSelect:
                {
                    static const char* names[] = { "N5", "N4", "N3", "N2", "N1", TR_NOOP ("Root"), TR_NOOP ("Fixed") };
                    return row >= 5 ? tr (names[row]) : names[row];
                }
                case octave: return row == 3 ? "0" : (row < 3 ? "+" : "") + juce::String (3 - row);
                case gate:
                {
                    static const char* names[] = { "32x", "16x", "8x", "4x", "2x", "1x", "1/2", "1/4", "1/8" };
                    return names[row];
                }
                case stepType:
                {
                    static const char* names[] = { TR_NOOP ("Random"), TR_NOOP ("Chord"), TR_NOOP ("Tie"), TR_NOOP ("Rest"), TR_NOOP ("Note"), TR_NOOP ("Off") };
                    return tr (names[row]);
                }
                default: return {};
            }
        }
        // row ↔ value: the bit lanes have a bit per row (top = highest), the others a value per row
        bool rowSet (int value, int row) const
        {
            if (layer() == noteSelect || layer() == octave)
                return (value & (1 << (6 - row))) != 0;
            return value == (layer() == gate ? 5 - row : 5 - row);
        }
        int barMin() const { return layer() == scaleStep ? (owner->settings.get (14) == 2 || owner->settings.get (14) == 0 ? -12 : 0) : 0; }
        int barMax() const { return layer() == scaleStep ? 12 : layer() == gate ? 16 : 127; }

        juce::Rectangle<int> cells() const { return getLocalBounds().withTrimmedLeft (labelWidth).withTrimmedBottom (18); }
        int stepAt (int x) const
        {
            const auto c = cells();
            return owner->firstStep() + juce::jlimit (0, 15, (x - c.getX()) * 16 / std::max (1, c.getWidth()));
        }
        int rowAt (int y) const
        {
            const auto c = cells();
            return juce::jlimit (0, rows() - 1, (y - c.getY()) * rows() / std::max (1, c.getHeight()));
        }

        void paint (juce::Graphics& g) override
        {
            const auto& s = owner->settings;
            const auto c = cells();
            const auto steps = s.get (S::steps);
            const auto lane = laneOf (layer());
            const auto colour = laneColour (layer());
            const auto w = c.getWidth() / 16.0f;
            g.setColour (theme::colour::bg0);
            g.fillRoundedRectangle (c.toFloat().expanded (2.0f), 3.0f);
            g.setFont (theme::font (theme::type::caption));
            for (int k = 0; k < 16; ++k)
            {
                const auto step = owner->firstStep() + k;
                const auto x = c.getX() + k * w;
                const auto used = step < steps;
                const auto value = (int) s.current().lanes[(std::size_t) lane][(std::size_t) step];
                const auto type = (int) s.current().lanes[S::stepType][(std::size_t) step];
                const auto silent = type == S::off || type == S::rest;
                g.setColour (k % 4 == 0 ? theme::colour::textPrimary : theme::colour::textSecondary);
                g.drawText (juce::String (step + 1), juce::Rectangle<float> (x, (float) c.getBottom() + 3.0f, w, 14.0f), juce::Justification::centred);
                const auto alpha = used ? 1.0f : 0.35f;
                if (! bars())
                {
                    const auto h = c.getHeight() / (float) rows();
                    for (int r = 0; r < rows(); ++r)
                    {
                        const auto cell = juce::Rectangle<float> (x, c.getY() + r * h, w, h).reduced (1.0f);
                        g.setColour ((k / 4 % 2 == 0 ? theme::colour::bg4 : theme::colour::bg3).withMultipliedAlpha (alpha));
                        g.fillRect (cell);
                        if (rowSet (value, r))
                        {
                            g.setColour (colour.withMultipliedAlpha (alpha * (layer() == noteSelect && (silent || type == S::chord || type == S::random) ? 0.4f : 1.0f)));
                            g.fillRect (cell);
                            g.setColour (juce::Colours::white.withAlpha (alpha));
                            const auto label = layer() == noteSelect ? rowName (r) : owner->text (noteSelect, step);
                            if (cell.getWidth() > 24.0f)
                                g.drawText (label, cell, juce::Justification::centred);
                        }
                    }
                }
                else
                {
                    const auto lo = barMin(), hi = barMax();
                    const auto zero = lo < 0 ? c.getY() + c.getHeight() * (float) hi / (float) (hi - lo) : (float) c.getBottom();
                    const auto y = c.getY() + c.getHeight() * (float) (hi - juce::jlimit (lo, hi, value)) / (float) (hi - lo);
                    const auto column = juce::Rectangle<float> (x, (float) c.getY(), w, (float) c.getHeight()).reduced (1.0f, 0.0f);
                    g.setColour ((k / 4 % 2 == 0 ? theme::colour::bg4 : theme::colour::bg3).withMultipliedAlpha (alpha * 0.6f));
                    g.fillRect (column);
                    auto bar = juce::Rectangle<float>::leftTopRightBottom (column.getX(), std::min (y, zero), column.getRight(), std::max (y, zero));
                    g.setColour (colour.withMultipliedAlpha (alpha * (silent ? 0.4f : 1.0f)));
                    g.fillRect (bar.getHeight() < 2.0f ? bar.withHeight (2.0f).withY (zero - 1.0f) : bar);
                    g.setColour (juce::Colours::white.withAlpha (alpha));
                    g.drawText (owner->text (layer(), step), column.withHeight (16.0f).withY (std::min (y, zero) - (std::min (y, zero) > c.getY() + 16 ? 16.0f : 0.0f)),
                                juce::Justification::centred);
                }
            }
            // row labels / scale
            g.setColour (theme::colour::textSecondary);
            if (! bars())
            {
                const auto h = c.getHeight() / (float) rows();
                for (int r = 0; r < rows(); ++r)
                    g.drawText (rowName (r), juce::Rectangle<float> (0.0f, c.getY() + r * h, labelWidth - 8.0f, h), juce::Justification::centredRight);
            }
            else
                for (const auto v : { barMax(), (barMin() + barMax()) / 2, barMin() })
                {
                    const auto y = c.getY() + c.getHeight() * (float) (barMax() - v) / (float) (barMax() - barMin());
                    g.drawText (juce::String (v), juce::Rectangle<float> (0.0f, y - 7.0f, labelWidth - 8.0f, 14.0f), juce::Justification::centredRight);
                }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            lastStep = -1;
            if (! bars())
            {
                const auto step = stepAt (e.x);
                const auto row = rowAt (e.y);
                const auto value = (int) owner->settings.current().lanes[(std::size_t) laneOf (layer())][(std::size_t) step];
                painting = ! rowSet (value, row); // (a poly lane: the click toggles that row, a drag paints the same)
                paintRow = row;
            }
            mouseDrag (e);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            const auto step = stepAt (e.x);
            const auto lane = laneOf (layer());
            const auto right = e.mods.isPopupMenu();
            if (! bars())
            {
                if (step == lastStep)
                    return;
                lastStep = step;
                const auto l = layer();
                const auto row = paintRow;
                const auto set = painting;
                const auto poly = (l == noteSelect && owner->settings.get (S::polyKeys) != 0) || (l == octave && owner->settings.get (S::polyOctave) != 0);
                owner->change ([=] (S& s) {
                    auto& v = s.current().lanes[(std::size_t) lane][(std::size_t) step];
                    if (l == noteSelect || l == octave)
                    {
                        const auto bit = 6 - row;
                        if (right)
                            v = (std::int8_t) (l == octave ? 0x08 : 0); // (right-click: no key / octave 0)
                        else if (poly)
                            v = (std::int8_t) (set ? (v | (1 << bit)) : (v & ~(1 << bit)));
                        else
                            v = (std::int8_t) (1 << bit);
                    }
                    else
                        v = (std::int8_t) (right ? (l == stepType ? S::normal : 0) : 5 - row);
                });
                return;
            }
            const auto c = cells();
            const auto lo = barMin(), hi = barMax();
            const auto value = right ? (layer() == velocity ? 96 : 0)
                                     : juce::jlimit (lo, hi, (int) std::lround (hi - (e.y - c.getY()) * (double) (hi - lo) / std::max (1, c.getHeight())));
            owner->change ([=] (S& s) { s.current().lanes[(std::size_t) lane][(std::size_t) step] = (std::int8_t) value; });
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            // the wheel moves a step's value (FL: moves the note up / down)
            const auto step = stepAt (e.x);
            const auto lane = laneOf (layer());
            const auto delta = w.deltaY > 0 ? 1 : w.deltaY < 0 ? -1 : 0;
            if (delta == 0)
                return;
            const auto l = layer();
            owner->change ([=] (S& s) {
                auto& v = s.current().lanes[(std::size_t) lane][(std::size_t) step];
                if (l == noteSelect || l == octave) // (shift the bits one row)
                {
                    const auto shifted = delta > 0 ? (v << 1) : ((std::uint8_t) v >> 1);
                    if ((shifted & 0x7f) != 0)
                        v = (std::int8_t) (shifted & 0x7f);
                }
                else
                    s.set (0x80 + lane * 64 + step, v + delta);
            });
        }

        int lastStep = -1, paintRow = 0;
        bool painting = true;
    };

    // one lane in brief: its values on the page; a click shows it in the big grid
    struct LaneRow final : juce::Component
    {
        SequencerBody* owner = nullptr;
        int layer = 0;
        void paint (juce::Graphics& g) override
        {
            const auto steps = owner->settings.get (S::steps);
            const auto w = getWidth() / 16.0f;
            const auto colour = laneColour (layer);
            g.setFont (theme::font (theme::type::caption));
            for (int k = 0; k < 16; ++k)
            {
                const auto step = owner->firstStep() + k;
                const auto cell = juce::Rectangle<float> (k * w, 0.0f, w, (float) getHeight()).reduced (1.0f, 1.0f);
                const auto alpha = step < steps ? 1.0f : 0.3f;
                g.setColour (colour.withMultipliedAlpha (alpha * (layer == owner->shown ? 1.0f : 0.75f)));
                g.fillRect (cell);
                g.setColour (juce::Colours::black.withAlpha (0.8f * alpha));
                g.drawText (owner->text (layer, step), cell, juce::Justification::centred);
            }
        }
        void mouseDown (const juce::MouseEvent&) override { owner->showLayer (layer); }
    };

private:
    void showLayer (int l)
    {
        shown = l;
        for (int k = 0; k < layerCount; ++k)
            laneButtons[(std::size_t) k].setToggleState (k == shown, juce::dontSendNotification);
        grid.repaint();
        for (auto& r : rows)
            r.repaint();
    }

    void change (std::function<void (S&)> f)
    {
        if (edit)
            edit ([f] (std::vector<std::uint8_t>& fl) {
                auto s = vfx::parseSequencer (fl).value_or (vfx::defaultSequencer());
                f (s);
                fl = vfx::writeSequencer (s);
            });
    }

    void toggle (juce::ToggleButton& b, const juce::String& text, int param, const juce::String& hint)
    {
        b.setButtonText (text);
        b.onClick = [this, &b, param] { change ([param, on = b.getToggleState()] (S& s) { s.set (param, on ? 1 : 0); }); };
        ui::setHint (b, hint);
        addAndMakeVisible (b);
        toggles.push_back ({ &b, param });
    }

    void combo (juce::ComboBox& c, const juce::String& name, int param, const juce::StringArray& items)
    {
        c.setName (name);
        c.addItemList (items, 1);
        c.onChange = [this, &c, param] { change ([param, v = c.getSelectedItemIndex() + S::minimum (param)] (S& s) { s.set (param, v); }); };
        ui::setHint (c, name);
        addAndMakeVisible (c);
        combos.push_back ({ &c, param });
    }

    void box (std::unique_ptr<Knob>& k, const juce::String& name, int param, std::function<juce::String (double)> text = nullptr)
    {
        k = std::make_unique<Knob> (intSpec (name, S::minimum (param), S::maximum (param), defaultOf (param), std::move (text)),
                                    [this, param] { return (double) settings.get (param); },
                                    [this, param] (double v) { change ([param, v] (S& s) { s.set (param, (int) std::lround (v)); }); });
        k->caption = name;
        k->box = true;
        addAndMakeVisible (*k);
        boxes.push_back (k.get());
    }

    static int defaultOf (int param)
    {
        static const auto blank = [] {
            auto s = vfx::defaultSequencer();
            s.set (S::currentProgram, 0);
            return s;
        }();
        return blank.get (param);
    }

    void showProgramMenu()
    {
        juce::PopupMenu menu;
        for (int group = 0; group < (int) settings.programs.size(); group += 16)
        {
            juce::PopupMenu sub;
            for (int p = group; p < std::min (group + 16, (int) settings.programs.size()); ++p)
                sub.addItem (juce::String (p).paddedLeft ('0', 3) + ". " + juce::String (settings.programs[(std::size_t) p].nameText()), true,
                             p == settings.program(), [this, p] { change ([p] (S& s) { s.set (S::currentProgram, p); }); });
            menu.addSubMenu (juce::String (group).paddedLeft ('0', 3) + "-" + juce::String (group + 15).paddedLeft ('0', 3), sub, true, nullptr,
                             settings.program() / 16 == group / 16);
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&program));
    }

    void stepProgram (int delta)
    {
        const auto n = std::max (1, (int) settings.programs.size());
        change ([delta, n] (S& s) { s.set (S::currentProgram, (s.program() + delta + n) % n); });
    }

    S settings = vfx::defaultSequencer();
    int shown = noteSelect;
    juce::TextButton program, prevProgram { "<" }, nextProgram { ">" }, dice { "?" }, shiftLeft { "<<" }, shiftRight { ">>" };
    std::array<juce::TextButton, 4> pages;
    std::array<juce::TextButton, layerCount> laneButtons;
    juce::ToggleButton pageLock, latch, polyOctave, polyKeys, gateLaneMode;
    juce::ComboBox arpMode, programMode, order, missing, missingOctave, quantize, sync, restart, velocityMode, forceKey, forceScale, forceMode;
    juce::ComboBox chain, programChange;
    static std::string nameOf (const std::array<std::uint8_t, 48>& bytes)
    {
        std::string s;
        for (const auto b : bytes)
        {
            if (b == 0)
                break;
            s += (char) b; // (Latin-1: FL's names are ASCII)
        }
        return s;
    }
    std::unique_ptr<Knob> steps, gatePercent, swing, fixedKey, smartBend, transpose, octaves, randomVelocity, randomGate, randomStart, outLow, outHigh;
    std::vector<std::pair<juce::ToggleButton*, int>> toggles;
    std::vector<std::pair<juce::ComboBox*, int>> combos;
    std::vector<Knob*> boxes;
    std::array<int, 5> sectionTops {};
    Grid grid;
    std::array<LaneRow, layerCount> rows;
};

// ---------------------------------------------------------------------------------------------------------------
// VFX Script: the script and the values of its controls, kept as FL saved them (LYNX does not run Python)

// Python syntax colours for the script editor (keywords, strings, comments, numbers, builtins / decorators)
class PythonTokeniser final : public juce::CodeTokeniser
{
public:
    enum Token
    {
        plain,
        keyword,
        string,
        comment,
        number,
        builtin,
        punctuation
    };

    int readNextToken (juce::CodeDocument::Iterator& source) override
    {
        source.skipWhitespace();
        const auto c = source.peekNextChar();
        if (c == 0)
            return plain;
        if (c == '#')
        {
            source.skipToEndOfLine();
            return comment;
        }
        if (c == '"' || c == '\'')
        {
            readString (source, c);
            return string;
        }
        if (juce::CharacterFunctions::isDigit (c))
        {
            while (juce::CharacterFunctions::isLetterOrDigit (source.peekNextChar()) || source.peekNextChar() == '.' || source.peekNextChar() == '_')
                source.skip();
            return number;
        }
        if (c == '@')
        {
            source.skip();
            while (juce::CharacterFunctions::isLetterOrDigit (source.peekNextChar()) || source.peekNextChar() == '_' || source.peekNextChar() == '.')
                source.skip();
            return builtin;
        }
        if (juce::CharacterFunctions::isLetter (c) || c == '_')
        {
            juce::String word;
            while (juce::CharacterFunctions::isLetterOrDigit (source.peekNextChar()) || source.peekNextChar() == '_')
                word += juce::String::charToString (source.nextChar());
            // string prefixes: f"…", r'…', b"…"
            if (word.length() <= 2 && word.containsOnly ("rRbBfFuU") && (source.peekNextChar() == '"' || source.peekNextChar() == '\''))
            {
                readString (source, source.peekNextChar());
                return string;
            }
            static const juce::StringArray keywords { "False", "None", "True", "and", "as", "assert", "async", "await", "break", "class",
                                                      "continue", "def", "del", "elif", "else", "except", "finally", "for", "from", "global",
                                                      "if", "import", "in", "is", "lambda", "nonlocal", "not", "or", "pass", "raise",
                                                      "return", "try", "while", "with", "yield", "match", "case" };
            static const juce::StringArray builtins { "print", "len", "range", "int", "float", "str", "list", "dict", "tuple", "set",
                                                      "abs", "min", "max", "round", "sum", "enumerate", "zip", "isinstance", "self",
                                                      "super", "bool", "sorted", "reversed", "map", "filter", "any", "all", "type" };
            if (keywords.contains (word))
                return keyword;
            if (builtins.contains (word))
                return builtin;
            return plain;
        }
        source.skip();
        return punctuation;
    }

    juce::CodeEditorComponent::ColourScheme getDefaultColourScheme() override
    {
        juce::CodeEditorComponent::ColourScheme cs;
        cs.set ("Plain", theme::colour::textPrimary);
        cs.set ("Keyword", juce::Colour (0xffff7b72));
        cs.set ("String", juce::Colour (0xffa5d6a7));
        cs.set ("Comment", theme::colour::textDisabled.brighter (0.25f));
        cs.set ("Number", juce::Colour (0xfff5b942));
        cs.set ("Builtin", theme::colour::info);
        cs.set ("Punctuation", theme::colour::textSecondary);
        return cs;
    }

private:
    static void readString (juce::CodeDocument::Iterator& source, juce::juce_wchar quote)
    {
        source.skip();
        const auto triple = source.peekNextChar() == quote && [&] {
            auto probe = source;
            probe.skip();
            return probe.peekNextChar() == quote;
        }();
        if (triple)
        {
            source.skip();
            source.skip();
            int run = 0;
            while (! source.isEOF())
            {
                const auto ch = source.nextChar();
                if (ch == '\\')
                {
                    source.skip();
                    run = 0;
                    continue;
                }
                run = ch == quote ? run + 1 : 0;
                if (run == 3)
                    return;
            }
            return;
        }
        if (source.peekNextChar() == quote) // ''
        {
            source.skip();
            return;
        }
        while (! source.isEOF())
        {
            const auto ch = source.nextChar();
            if (ch == '\\')
                source.skip();
            else if (ch == quote || ch == '\n' || ch == '\r')
                return;
        }
    }
};

// The script's line of an error ("File "<script>", line 12" in Python's traceback); 0 = none
int errorLine (const std::string& error)
{
    int line = 0;
    for (std::size_t at = error.find ("<script>"); at != std::string::npos; at = error.find ("<script>", at + 1))
    {
        const auto l = error.find ("line ", at);
        if (l != std::string::npos)
            line = std::atoi (error.c_str() + l + 5);
    }
    return line;
}

// The error's last line (type: message)
juce::String errorSummary (const std::string& error)
{
    auto lines = juce::StringArray::fromLines (juce::String::fromUTF8 (error.c_str()));
    lines.removeEmptyStrings();
    return lines.isEmpty() ? juce::String() : lines[lines.size() - 1].trim();
}

// VFX Script (round 165d): FL's tabs — User interface (the controls the script declares), Script (the code),
// Log (print() and errors), API reference. LYNX runs the script with its built-in Python.
class ScriptBody final : public Body, private juce::Timer, private juce::CodeDocument::Listener
{
public:
    ScriptBody()
    {
        const juce::StringArray names { tr ("User interface"), tr ("Script"), tr ("Log"), tr ("API reference") };
        for (int i = 0; i < 4; ++i)
        {
            auto* b = tabs.add (new juce::TextButton (names[i]));
            b->setClickingTogglesState (false);
            b->setWantsKeyboardFocus (false);
            b->onClick = [this, i] { showTab (i); };
            addAndMakeVisible (b);
        }

        // User interface
        controlsView.setViewedComponent (&controls, false);
        controlsView.setScrollBarsShown (true, false);
        addChildComponent (controlsView);

        // Script
        editor = std::make_unique<juce::CodeEditorComponent> (document, &tokeniser);
        editor->setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
        editor->setTabSize (4, true);
        editor->setLineNumbersShown (true);
        editor->setColour (juce::CodeEditorComponent::backgroundColourId, theme::colour::bg0);
        editor->setColour (juce::CodeEditorComponent::lineNumberBackgroundId, theme::colour::bg1);
        editor->setColour (juce::CodeEditorComponent::lineNumberTextId, theme::colour::textDisabled);
        editor->setColour (juce::CodeEditorComponent::defaultTextColourId, theme::colour::textPrimary);
        editor->setColour (juce::CodeEditorComponent::highlightColourId, theme::colour::accentMuted);
        editor->setColour (juce::CaretComponent::caretColourId, theme::colour::textPrimary);
        addChildComponent (*editor);
        document.addListener (this);
        apply.setButtonText (tr ("Apply (Ctrl+Enter)"));
        apply.onClick = [this] { applySource(); };
        ui::setHint (apply, tr ("Runs the edited script (and keeps it in the project). A script with an error is kept but not run."));
        revert.setButtonText (tr ("Revert"));
        revert.onClick = [this] { setEditorText (loaded); };
        ui::setHint (revert, tr ("Goes back to the script that is running"));
        restart.setButtonText (tr ("Restart"));
        restart.onClick = [this] {
            if (monitor != nullptr)
                monitor->restart();
        };
        ui::setHint (restart, tr ("Runs the script again from the start (its variables start over, the controls keep their values)"));
        errorButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
        errorButton.setColour (juce::TextButton::textColourOffId, theme::colour::record);
        errorButton.setConnectedEdges (15);
        errorButton.onClick = [this] { gotoErrorLine(); };
        ui::setHint (errorButton, tr ("Click: go to the line of the error"));
        position.setFont (theme::font (theme::type::caption));
        position.setColour (juce::Label::textColourId, theme::colour::textSecondary);
        position.setJustificationType (juce::Justification::centredRight);
        for (juce::Component* c : { (juce::Component*) &apply, (juce::Component*) &revert, (juce::Component*) &restart, (juce::Component*) &errorButton,
                                    (juce::Component*) &position })
            addChildComponent (c);

        // Log, API reference
        for (auto* t : { &log, &reference })
        {
            t->setMultiLine (true, true);
            t->setReadOnly (true);
            t->setScrollbarsShown (true);
            t->setCaretVisible (false);
            t->setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.5f, juce::Font::plain));
            t->setColour (juce::TextEditor::backgroundColourId, theme::colour::bg0);
            addChildComponent (t);
        }
        reference.setText (juce::String::fromUTF8 (vfx::script::apiReference()), false);
        logHint.setText (tr ("Use print() in the script to write to this log"), juce::dontSendNotification);
        logHint.setFont (theme::font (theme::type::caption));
        logHint.setColour (juce::Label::textColourId, theme::colour::textSecondary);
        addChildComponent (logHint);
        clearLog.setButtonText (tr ("Clear"));
        clearLog.onClick = [this] {
            if (monitor != nullptr)
                monitor->clearLog();
            log.clear();
        };
        addChildComponent (clearLog);

        showTab (0);
        startTimerHz (15);
    }

    ~ScriptBody() override { document.removeListener (this); }

    void setTag (std::uint32_t t) override
    {
        if (t == tag)
            return;
        tag = t;
        monitor = nullptr;
        seenLog = ~std::uint64_t {};
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        settings = vfx::parseScript (fl).value_or (vfx::defaultScript());
        const auto source = settings.source();
        if (source != loaded)
        {
            const auto pending = currentText() != loaded; // (an edit in progress stays)
            loaded = source;
            if (! pending)
                setEditorText (loaded);
        }
        const auto described = vfx::script::describe (settings);
        auto full = std::make_shared<const vfx::script::Info> (vfx::script::withSurfaceControls (*described, settings));
        const auto layoutChanged = info == nullptr || ! sameLayout (*info, *full);
        info = full;
        stateValues = vfx::script::valuesOf (*info, settings);
        if (layoutChanged)
            buildControls();
        values = stateValues;
        syncControls();
        updateStatus();
        updateButtons();
    }

    int preferredWidth() const override { return 760; }
    int preferredHeight() const override { return 520; }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (current == 1 && (key == juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::commandModifier, 0)
                             || key == juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0)))
        {
            applySource();
            return true;
        }
        return false;
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10, 6);
        auto tabRow = area.removeFromTop (26);
        for (auto* b : tabs)
        {
            const auto w = juce::GlyphArrangement::getStringWidthInt (theme::font (theme::type::body), b->getButtonText()) + 26;
            b->setBounds (tabRow.removeFromLeft (w));
            tabRow.removeFromLeft (2);
        }
        area.removeFromTop (6);
        controlsView.setBounds (area);
        layoutControls();

        auto script = area;
        auto bar = script.removeFromBottom (30).withTrimmedTop (4);
        apply.setBounds (bar.removeFromLeft (150));
        bar.removeFromLeft (6);
        revert.setBounds (bar.removeFromLeft (80));
        bar.removeFromLeft (6);
        restart.setBounds (bar.removeFromLeft (80));
        position.setBounds (bar.removeFromRight (90));
        bar.removeFromLeft (8);
        errorButton.setBounds (bar);
        editor->setBounds (script);

        auto logArea = area;
        auto logBar = logArea.removeFromBottom (30).withTrimmedTop (4);
        clearLog.setBounds (logBar.removeFromRight (80));
        logHint.setBounds (logBar);
        log.setBounds (logArea);
        reference.setBounds (area);
    }

    void paint (juce::Graphics& g) override
    {
        // the selected tab
        if (auto* b = tabs[current])
        {
            g.setColour (theme::colour::accent);
            g.fillRect (b->getBounds().removeFromBottom (2));
        }
    }

private:
    // --- the controls of the User interface tab --------------------------------------------------------------------
    struct Row
    {
        int control = -1;              // index in info->controls; −1 = a group header
        juce::String group;
        std::unique_ptr<juce::Label> label;
        std::unique_ptr<juce::Component> widget;
    };

    static bool sameLayout (const vfx::script::Info& a, const vfx::script::Info& b)
    {
        if (a.controls.size() != b.controls.size() || a.outputs != b.outputs || a.title != b.title || a.description != b.description || a.error != b.error)
            return false;
        for (std::size_t k = 0; k < a.controls.size(); ++k)
        {
            const auto& x = a.controls[k];
            const auto& y = b.controls[k];
            if (x.type != y.type || x.name != y.name || x.minimum != y.minimum || x.maximum != y.maximum || x.options != y.options || x.defaultValue != y.defaultValue)
                return false;
        }
        return true;
    }

    class Controls final : public juce::Component
    {
    public:
        std::function<void (juce::Graphics&)> painter;
        void paint (juce::Graphics& g) override
        {
            if (painter)
                painter (g);
        }
    };

    void buildControls()
    {
        rows.clear();
        controls.removeAllChildren();
        if (info == nullptr)
            return;
        juce::String group = "\x01";
        for (int k = 0; k < (int) info->controls.size(); ++k)
        {
            const auto& c = info->controls[(std::size_t) k];
            const auto g = juce::String::fromUTF8 (c.group.c_str());
            if (g != group && g.isNotEmpty())
            {
                Row header;
                header.group = g;
                rows.push_back (std::move (header));
            }
            group = g;
            Row row;
            row.control = k;
            row.label = std::make_unique<juce::Label> (juce::String(), juce::String::fromUTF8 (c.label.c_str()));
            row.label->setFont (theme::font (theme::type::small));
            row.label->setJustificationType (juce::Justification::centredRight);
            row.label->setColour (juce::Label::textColourId, theme::colour::textSecondary);
            row.label->setMinimumHorizontalScale (1.0f);
            controls.addAndMakeVisible (*row.label);
            const auto hint = juce::String::fromUTF8 ((c.hint.empty() ? c.label : c.hint).c_str());
            using T = vfx::script::Control::Type;
            switch (c.type)
            {
                case T::checkbox:
                {
                    auto b = std::make_unique<juce::ToggleButton>();
                    b->onClick = [this, k, raw = b.get()] { setValue (k, raw->getToggleState() ? 1.0 : 0.0, {}); };
                    ui::setHint (*b, hint);
                    row.widget = std::move (b);
                    break;
                }
                case T::combo:
                {
                    auto box = std::make_unique<juce::ComboBox>();
                    for (int o = 0; o < (int) c.options.size(); ++o)
                        box->addItem (juce::String::fromUTF8 (c.options[(std::size_t) o].c_str()), o + 1);
                    box->onChange = [this, k, raw = box.get()] {
                        if (raw->getSelectedId() > 0)
                            setValue (k, raw->getSelectedId() - 1, {});
                    };
                    ui::setHint (*box, hint);
                    row.widget = std::move (box);
                    break;
                }
                case T::text:
                {
                    auto t = std::make_unique<juce::TextEditor>();
                    t->setFont (theme::font (theme::type::small));
                    t->onReturnKey = [this, k, raw = t.get()] { setValue (k, 0.0, raw->getText().toStdString()); };
                    t->onFocusLost = t->onReturnKey;
                    ui::setHint (*t, hint);
                    row.widget = std::move (t);
                    break;
                }
                default:
                {
                    ui::ValueSpec spec;
                    spec.name = juce::String::fromUTF8 (c.label.c_str());
                    const auto lo = c.type == T::value || c.type == T::surface ? 0.0 : c.minimum;
                    const auto hi = c.type == T::value || c.type == T::surface ? 1.0 : c.maximum;
                    spec.minimum = std::min (lo, hi);
                    spec.maximum = std::max (lo, hi) > spec.minimum ? std::max (lo, hi) : spec.minimum + 1.0;
                    spec.defaultValue = c.clampValue (c.defaultValue);
                    if (c.type == T::knobInt)
                    {
                        spec.interval = 1.0;
                        spec.toText = [] (double v) { return juce::String ((int) std::lround (v)); };
                    }
                    else
                        spec.toText = [] (double v) { return juce::String (v, std::abs (v) >= 100.0 ? 1 : 2); };
                    auto knob = std::make_unique<Knob> (
                        spec, [this, k] { return (std::size_t) k < values.numbers.size() ? values.numbers[(std::size_t) k] : 0.0; },
                        [this, k] (double v) { setValue (k, v, {}); });
                    ui::setHint (*knob, hint);
                    row.widget = std::move (knob);
                    break;
                }
            }
            controls.addAndMakeVisible (*row.widget);
            rows.push_back (std::move (row));
        }
        controls.painter = [this] (juce::Graphics& g) { paintControls (g); };
        layoutControls();
    }

    static int rowHeight (const vfx::script::Control& c)
    {
        using T = vfx::script::Control::Type;
        return c.type == T::knob || c.type == T::knobInt || c.type == T::value || c.type == T::surface ? 50 : 30;
    }

    void layoutControls()
    {
        const auto width = std::max (200, controlsView.getWidth() - controlsView.getScrollBarThickness());
        // the title and the description
        const auto text = headerText();
        const auto descLines = text.isEmpty() ? 0 : juce::jlimit (1, 6, 1 + juce::GlyphArrangement::getStringWidthInt (theme::font (theme::type::body), text) / std::max (1, width - 20));
        int y = 4 + descLines * 18 + (descLines > 0 ? 8 : 0);
        statusArea = statusText.isNotEmpty() ? juce::Rectangle<int> (6, y, width - 12, 34) : juce::Rectangle<int>();
        if (statusText.isNotEmpty())
            y += 40;
        headerHeight = y;
        // two columns of label + control, a group header across both
        const auto column = (width - 20) / 2;
        int col = 0, lineHeight = 0;
        groupHeaders.clear();
        for (auto& r : rows)
        {
            if (r.control < 0)
            {
                if (col != 0)
                {
                    y += lineHeight;
                    col = 0;
                    lineHeight = 0;
                }
                y += 6;
                groupHeaders.push_back ({ r.group, juce::Rectangle<int> (6, y, width - 12, 22) });
                y += 28;
                continue;
            }
            const auto& c = info->controls[(std::size_t) r.control];
            const auto h = rowHeight (c);
            auto cell = juce::Rectangle<int> (10 + col * column, y, column, h);
            r.label->setBounds (cell.removeFromLeft (std::min (150, column / 2)).reduced (2, 0));
            cell.removeFromLeft (8);
            using T = vfx::script::Control::Type;
            if (c.type == T::checkbox)
                r.widget->setBounds (cell.removeFromLeft (28).withSizeKeepingCentre (26, 24));
            else if (c.type == T::combo || c.type == T::text)
            {
                const auto w = std::max (40, std::min (190, cell.getWidth() - 6));
                r.widget->setBounds (cell.removeFromLeft (w).withSizeKeepingCentre (w, 24));
            }
            else
                r.widget->setBounds (cell.removeFromLeft (56));
            lineHeight = std::max (lineHeight, h);
            if (++col == 2)
            {
                y += lineHeight + 4;
                col = 0;
                lineHeight = 0;
            }
        }
        if (col != 0)
            y += lineHeight + 4;
        outputsTop = y + 8;
        if (info != nullptr && ! info->outputs.empty())
            y = outputsTop + 26 + (int) info->outputs.size() * 18;
        controls.setSize (width, std::max (y + 10, controlsView.getHeight()));
        repaint();
        controls.repaint();
    }

    juce::String headerText() const
    {
        if (info == nullptr)
            return {};
        auto title = juce::String::fromUTF8 (info->title.c_str()).trim();
        auto desc = juce::String::fromUTF8 (info->description.c_str()).trim();
        if (title.isNotEmpty() && desc.isNotEmpty())
            return title + ": " + desc;
        return title + desc;
    }

    void paintControls (juce::Graphics& g)
    {
        const auto width = controls.getWidth();
        const auto text = headerText();
        g.setColour (theme::colour::textPrimary);
        g.setFont (theme::font (theme::type::body));
        if (text.isNotEmpty())
            g.drawFittedText (text, juce::Rectangle<int> (6, 4, width - 12, headerHeight - 8 - (statusText.isNotEmpty() ? 40 : 0)), juce::Justification::topLeft, 6, 1.0f);
        else if (info != nullptr && info->compiled && info->controls.empty())
        {
            g.setColour (theme::colour::textSecondary);
            g.drawText (tr ("This script has no controls."), juce::Rectangle<int> (6, 4, width - 12, 18), juce::Justification::centredLeft);
        }
        // a script that does not run: why
        if (statusText.isNotEmpty())
        {
            g.setColour (theme::colour::record.withAlpha (0.12f));
            g.fillRoundedRectangle (statusArea.toFloat(), 3.0f);
            g.setColour (theme::colour::record);
            g.setFont (theme::font (theme::type::small));
            g.drawFittedText (statusText, statusArea.reduced (8, 2), juce::Justification::centredLeft, 2);
        }
        for (const auto& [name, r] : groupHeaders)
        {
            g.setColour (theme::colour::bg3);
            g.fillRect (r);
            g.setColour (theme::colour::textPrimary);
            g.setFont (theme::font (theme::type::small, true));
            g.drawText (name, r.reduced (8, 0), juce::Justification::centredLeft);
        }
        if (info != nullptr && ! info->outputs.empty())
        {
            g.setColour (theme::colour::textSecondary);
            g.setFont (theme::font (theme::type::caption));
            g.drawText (theme::caps (tr ("Output controllers")), juce::Rectangle<int> (6, outputsTop, width - 12, 18), juce::Justification::centredLeft);
            for (std::size_t k = 0; k < info->outputs.size(); ++k)
            {
                const auto y = outputsTop + 22 + (int) k * 18;
                g.setColour (theme::colour::textSecondary);
                g.drawText (juce::String::fromUTF8 (info->outputs[k].c_str()), juce::Rectangle<int> (10, y, 150, 16), juce::Justification::centredLeft, true);
                const auto bar = juce::Rectangle<float> (166.0f, (float) y + 4.0f, (float) std::max (40, width - 186), 8.0f);
                g.setColour (theme::colour::bg0);
                g.fillRoundedRectangle (bar, 3.0f);
                const auto v = k < outputs.size() ? juce::jlimit (0.0f, 1.0f, outputs[k]) : (float) info->outputDefaults[k];
                g.setColour (theme::colour::automation);
                g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * v), 3.0f);
            }
        }
    }

    void syncControls()
    {
        using T = vfx::script::Control::Type;
        for (auto& r : rows)
        {
            if (r.control < 0 || (std::size_t) r.control >= values.numbers.size())
                continue;
            const auto& c = info->controls[(std::size_t) r.control];
            const auto v = values.numbers[(std::size_t) r.control];
            if (c.type == T::checkbox)
                static_cast<juce::ToggleButton*> (r.widget.get())->setToggleState (v >= 0.5, juce::dontSendNotification);
            else if (c.type == T::combo)
                static_cast<juce::ComboBox*> (r.widget.get())->setSelectedId ((int) std::lround (v) + 1, juce::dontSendNotification);
            else if (c.type == T::text)
            {
                auto* t = static_cast<juce::TextEditor*> (r.widget.get());
                if (! t->hasKeyboardFocus (true))
                    t->setText (juce::String::fromUTF8 (values.texts[(std::size_t) r.control].c_str()), false);
            }
            else
                r.widget->repaint();
        }
    }

    // A control changed by the user: kept in the state ([Parameters]), which the running script takes at once
    void setValue (int k, double value, const std::string& text)
    {
        if (info == nullptr || k < 0 || (std::size_t) k >= info->controls.size())
            return;
        const auto& c = info->controls[(std::size_t) k];
        values.numbers[(std::size_t) k] = c.clampValue (value);
        if (c.type == vfx::script::Control::Type::text)
            values.texts[(std::size_t) k] = text;
        syncControls();
        if (edit)
            edit ([full = info, v = values] (std::vector<std::uint8_t>& fl) {
                auto s = vfx::parseScript (fl).value_or (vfx::defaultScript());
                vfx::script::writeValues (s, *full, v);
                fl = vfx::writeScript (s);
            });
    }

    // --- the Script tab -------------------------------------------------------------------------------------------
    std::string currentText() const { return document.getAllContent().replace ("\r\n", "\n").toStdString(); }

    void setEditorText (const std::string& text)
    {
        document.replaceAllContent (juce::String::fromUTF8 (text.c_str()));
        document.clearUndoHistory();
        document.setSavePoint();
        updateButtons();
    }

    void applySource()
    {
        const auto text = currentText();
        if (text == loaded)
        {
            if (monitor != nullptr) // (the same script: Apply runs it again, like Restart)
                monitor->restart();
            return;
        }
        if (edit)
            edit ([text] (std::vector<std::uint8_t>& fl) {
                auto s = vfx::parseScript (fl).value_or (vfx::defaultScript());
                s.setSource (text);
                fl = vfx::writeScript (s);
            });
    }

    void gotoErrorLine()
    {
        if (errorLineNumber <= 0)
            return;
        showTab (1);
        juce::CodeDocument::Position pos (document, errorLineNumber - 1, 0);
        editor->moveCaretTo (pos, false);
        editor->moveCaretToEndOfLine (true);
        editor->grabKeyboardFocus();
    }

    void codeDocumentTextInserted (const juce::String&, int) override { updateButtons(); }
    void codeDocumentTextDeleted (int, int) override { updateButtons(); }

    void updateButtons()
    {
        const auto changed = currentText() != loaded;
        revert.setEnabled (changed);
        apply.setButtonText (changed ? tr ("Apply (Ctrl+Enter)") : tr ("Run again"));
    }

    // --- status, log, live values -----------------------------------------------------------------------------------
    void updateStatus()
    {
        std::string error = info != nullptr && ! info->compiled ? info->error : std::string();
        if (error.empty() && monitor != nullptr)
            error = monitor->status();
        errorLineNumber = errorLine (error);
        const auto summary = errorSummary (error);
        const auto text = summary.isEmpty() ? juce::String()
                          : errorLineNumber > 0 ? tr ("Line %1: ").replace ("%1", juce::String (errorLineNumber)) + summary
                                                : summary;
        if (text != statusText)
        {
            statusText = text;
            errorButton.setButtonText (text);
            errorButton.setVisible (current == 1 && text.isNotEmpty());
            layoutControls();
        }
    }

    void timerCallback() override
    {
        if (monitor == nullptr && tag != 0)
            monitor = vfx::script::monitorOf (tag);
        if (current == 1)
        {
            const auto caret = editor->getCaretPos();
            position.setText (tr ("Line %1, col %2").replace ("%1", juce::String (caret.getLineNumber() + 1)).replace ("%2", juce::String (caret.getIndexInLine() + 1)),
                              juce::dontSendNotification);
        }
        if (monitor == nullptr)
            return;
        if (const auto version = monitor->logVersion(); version != seenLog)
        {
            seenLog = version;
            auto text = juce::String::fromUTF8 (monitor->log().c_str());
            if (text != log.getText())
            {
                log.setText (text, false);
                log.moveCaretToEnd();
            }
            updateStatus();
        }
        // the values the script sees (automation, setNormalizedValue) and its output controllers
        auto live = monitor->liveValues();
        if (! live.numbers.empty() && live.numbers.size() == values.numbers.size() && live != values)
        {
            values = live;
            syncControls();
        }
        const auto outs = monitor->outputValues();
        if (outs != outputs)
        {
            outputs = outs;
            if (current == 0)
                controls.repaint();
        }
    }

    void showTab (int index)
    {
        current = index;
        controlsView.setVisible (index == 0);
        for (juce::Component* c : { (juce::Component*) editor.get(), (juce::Component*) &apply, (juce::Component*) &revert, (juce::Component*) &restart,
                                    (juce::Component*) &position })
            c->setVisible (index == 1);
        errorButton.setVisible (index == 1 && statusText.isNotEmpty());
        log.setVisible (index == 2);
        logHint.setVisible (index == 2);
        clearLog.setVisible (index == 2);
        reference.setVisible (index == 3);
        for (int i = 0; i < tabs.size(); ++i)
            tabs[i]->setColour (juce::TextButton::textColourOffId, i == index ? theme::colour::textPrimary : theme::colour::textSecondary);
        if (index == 1)
            editor->grabKeyboardFocus();
        repaint();
    }

    juce::OwnedArray<juce::TextButton> tabs;
    int current = 0;

    vfx::ScriptSettings settings;
    std::shared_ptr<const vfx::script::Info> info;
    vfx::script::Values stateValues, values;
    std::vector<float> outputs;
    std::uint32_t tag = 0;
    std::shared_ptr<vfx::script::Monitor> monitor;
    std::uint64_t seenLog = ~std::uint64_t {};

    juce::Viewport controlsView;
    Controls controls;
    std::vector<Row> rows;
    std::vector<std::pair<juce::String, juce::Rectangle<int>>> groupHeaders;
    int headerHeight = 0, outputsTop = 0;
    juce::String statusText;
    juce::Rectangle<int> statusArea;
    int errorLineNumber = 0;

    PythonTokeniser tokeniser;
    juce::CodeDocument document;
    std::unique_ptr<juce::CodeEditorComponent> editor;
    juce::TextButton apply, revert, restart, errorButton;
    juce::Label position;
    std::string loaded;

    juce::TextEditor log, reference;
    juce::Label logHint;
    juce::TextButton clearLog;
};

// A kind LYNX does not edit yet: says so (its notes pass through)
// ---------------------------------------------------------------------------------------------------------------
// LYNX's arpeggiators (core/VfxArp.cpp): the controls both share on top (rate, direction, octaves, swing, velocity,
// latch), then the Step Arpeggiator's step grid or the Euclidean Arpeggiator's three rhythm rings. The step that
// plays lights up while an editor is open.

template <typename S>
class ArpBody : public Body, private juce::Timer
{
public:
    ArpBody()
    {
        for (int r = 0; r < vfx::arpRateCount; ++r)
            rate.addItem (vfx::arpRateName (r), r + 1);
        rate.onChange = [this] { change ([v = rate.getSelectedId() - 1] (S& s) { s.common.rate = std::max (0, v); }); };
        ui::setHint (rate, tr ("Rate: the length of a step (T: triplet, D: dotted)"));
        static const char* directions[] = { TR_NOOP ("Up"), TR_NOOP ("Down"), TR_NOOP ("Up / down"), TR_NOOP ("Down / up"),
                                            TR_NOOP ("Random"), TR_NOOP ("As played"), TR_NOOP ("Chord") };
        static_assert (std::size (directions) == vfx::ArpCommon::directionCount);
        for (int d = 0; d < vfx::ArpCommon::directionCount; ++d)
            direction.addItem (tr (directions[d]), d + 1);
        direction.onChange = [this] { change ([v = direction.getSelectedId() - 1] (S& s) { s.common.direction = std::max (0, v); }); };
        ui::setHint (direction, tr ("Direction: the order the held notes play in (Chord: all of them on each step)"));
        velocityMode.addItem (tr ("Velocity: steps"), 1);
        velocityMode.addItem (tr ("Velocity: played"), 2);
        velocityMode.onChange = [this] { change ([v = velocityMode.getSelectedId() - 1] (S& s) { s.common.velocityMode = std::max (0, v); }); };
        ui::setHint (velocityMode, tr ("The notes' velocity: the steps' own, or the velocity the keys were played with"));
        latch.setButtonText (tr ("Latch"));
        latch.onClick = [this] { change ([on = latch.getToggleState()] (S& s) { s.common.latch = on; }); };
        ui::setHint (latch, tr ("Latch: the notes keep playing after the keys are released, until a new chord"));
        for (juce::Component* c : { (juce::Component*) &rate, (juce::Component*) &direction, (juce::Component*) &velocityMode, (juce::Component*) &latch })
            addAndMakeVisible (c);
        octaves = knob (tr ("Octaves"), 1, 4, 1, [this] { return settings.common.octaves; }, [] (S& s, int v) { s.common.octaves = v; });
        swing = knob (tr ("Swing"), 0, 100, 0, [this] { return settings.common.swing; }, [] (S& s, int v) { s.common.swing = v; },
                      [] (double v) { return juce::String ((int) v) + " %"; });
        startTimerHz (30);
    }

    ~ArpBody() override { watch (false); }

protected:
    static std::optional<S> parse (const std::vector<std::uint8_t>& fl)
    {
        if constexpr (std::is_same_v<S, vfx::StepArpSettings>)
            return vfx::parseStepArp (fl);
        else
            return vfx::parseEuclidArp (fl);
    }
    static S fallback()
    {
        if constexpr (std::is_same_v<S, vfx::StepArpSettings>)
            return vfx::defaultStepArp();
        else
            return vfx::defaultEuclidArp();
    }
    static std::vector<std::uint8_t> write (const S& s)
    {
        if constexpr (std::is_same_v<S, vfx::StepArpSettings>)
            return vfx::writeStepArp (s);
        else
            return vfx::writeEuclidArp (s);
    }
    // the steps playing, from the processor (item kind = layer, in = step)
    virtual void showPlaying (int layer, int step) = 0;

    void refreshCommon (const std::vector<std::uint8_t>& fl)
    {
        settings = parse (fl).value_or (fallback());
        rate.setSelectedId (settings.common.rate + 1, juce::dontSendNotification);
        direction.setSelectedId (settings.common.direction + 1, juce::dontSendNotification);
        velocityMode.setSelectedId (settings.common.velocityMode + 1, juce::dontSendNotification);
        latch.setToggleState (settings.common.latch, juce::dontSendNotification);
        for (auto* k : knobs)
            k->repaint();
    }

    // the shared controls in one row
    void layoutCommon (juce::Rectangle<int> row)
    {
        rate.setBounds (row.removeFromLeft (80).withSizeKeepingCentre (80, 24));
        row.removeFromLeft (6);
        direction.setBounds (row.removeFromLeft (120).withSizeKeepingCentre (120, 24));
        row.removeFromLeft (6);
        octaves->setBounds (row.removeFromLeft (64));
        row.removeFromLeft (6);
        swing->setBounds (row.removeFromLeft (64));
        row.removeFromLeft (6);
        velocityMode.setBounds (row.removeFromLeft (150).withSizeKeepingCentre (150, 24));
        row.removeFromLeft (8);
        latch.setBounds (row.removeFromLeft (80).withSizeKeepingCentre (80, 24));
    }

    void change (std::function<void (S&)> f)
    {
        f (settings); // (shown at once; the song's copy follows)
        repaint();
        if (edit)
            edit ([f] (std::vector<std::uint8_t>& fl) {
                auto s = parse (fl).value_or (fallback());
                f (s);
                fl = write (s);
            });
    }

    std::unique_ptr<Knob> knob (const juce::String& name, int lo, int hi, int def, std::function<int()> get, std::function<void (S&, int)> set,
                                std::function<juce::String (double)> text = nullptr)
    {
        auto k = std::make_unique<Knob> (intSpec (name, lo, hi, def, std::move (text)), [get] { return (double) get(); },
                                         [this, set] (double v) { change ([set, v = (int) std::lround (v)] (S& s) { set (s, v); }); });
        k->caption = name;
        k->box = true;
        addAndMakeVisible (*k);
        knobs.push_back (k.get());
        return k;
    }

    S settings = fallback();

private:

    void watch (bool on)
    {
        std::shared_ptr<Instrument> keep;
        if (auto* m = monitor (keep))
            m->watching = on;
    }

    void timerCallback() override
    {
        std::shared_ptr<Instrument> keep;
        auto* m = isShowing() ? monitor (keep) : nullptr;
        if (m == nullptr)
            return;
        m->watching = true;
        vfx::Monitor::Item items[64];
        for (int n; (n = m->pop (items, 64)) > 0;)
            for (int k = 0; k < n; ++k)
                showPlaying (items[k].kind, (int) items[k].in);
    }

    juce::ComboBox rate, direction, velocityMode;
    juce::ToggleButton latch;
    std::unique_ptr<Knob> octaves, swing;
    std::vector<Knob*> knobs;
};

class StepArpBody final : public ArpBody<vfx::StepArpSettings>
{
public:
    using S = vfx::StepArpSettings;

    StepArpBody()
    {
        steps = knob (tr ("Steps"), 1, S::maxSteps, 16, [this] { return settings.steps; }, [] (S& s, int v) { s.steps = v; });
        grid.owner = this;
        addAndMakeVisible (grid);
        randomize.setButtonText (tr ("Random"));
        reset.setButtonText (tr ("Reset"));
        for (auto* b : { &shiftLeft, &shiftRight, &randomize, &reset })
        {
            b->setWantsKeyboardFocus (false);
            addAndMakeVisible (b);
        }
        shiftLeft.onClick = [this] { rotate (1); };
        shiftRight.onClick = [this] { rotate (-1); };
        ui::setHint (shiftLeft, tr ("Shift the pattern one step earlier"));
        ui::setHint (shiftRight, tr ("Shift the pattern one step later"));
        randomize.onClick = [this] {
            auto& random = juce::Random::getSystemRandom();
            change ([seed = random.nextInt64()] (S& s) {
                juce::Random r (seed);
                for (int i = 0; i < s.steps; ++i)
                {
                    auto& st = s.step[(std::size_t) i];
                    st.on = i == 0 || r.nextFloat() < 0.75f;
                    st.velocity = 60 + r.nextInt (60);
                    st.transpose = r.nextFloat() < 0.2f ? (r.nextBool() ? 12 : 7) : 0;
                    st.gate = 25 + r.nextInt (70);
                }
            });
        };
        ui::setHint (randomize, tr ("A random pattern: steps, velocities, transpositions and gates"));
        reset.onClick = [this] { change ([] (S& s) { s.step = vfx::defaultStepArp().step; }); };
        ui::setHint (reset, tr ("Every step back to on, untransposed, half a step long"));
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        refreshCommon (fl);
        grid.repaint();
    }

    int preferredWidth() const override { return 860; }
    int preferredHeight() const override { return 330; }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12, 4);
        auto top = area.removeFromTop (40);
        reset.setBounds (top.removeFromRight (60).withSizeKeepingCentre (60, 24));
        top.removeFromRight (4);
        randomize.setBounds (top.removeFromRight (70).withSizeKeepingCentre (70, 24));
        top.removeFromRight (4);
        shiftRight.setBounds (top.removeFromRight (28).withSizeKeepingCentre (28, 24));
        shiftLeft.setBounds (top.removeFromRight (28).withSizeKeepingCentre (28, 24));
        top.removeFromRight (8);
        steps->setBounds (top.removeFromRight (64));
        layoutCommon (top);
        area.removeFromTop (8);
        grid.setBounds (area);
    }

private:
    void showPlaying (int, int step) override
    {
        if (grid.playing != step)
        {
            grid.playing = step;
            grid.repaint();
        }
    }

    void rotate (int by)
    {
        change ([by] (S& s) {
            const auto n = std::clamp (s.steps, 1, S::maxSteps);
            std::rotate (s.step.begin(), s.step.begin() + ((by % n) + n) % n, s.step.begin() + n);
        });
    }

    // The steps across, four lanes down: on / off, velocity, transpose, gate. Click or drag to set (a drag paints
    // along the steps); right-click a step resets that lane's value.
    struct Grid final : public juce::Component
    {
        enum Lane { onOff, velocity, transpose, gate, laneCount };
        static constexpr int labelWidth = 76;
        StepArpBody* owner = nullptr;
        int playing = -1;
        int dragLane = -1, lastStep = -1;
        bool paintOn = true;

        juce::Rectangle<float> laneArea (int lane) const
        {
            const float heights[] = { 22.0f, 1.0f, 1.0f, 1.0f };
            const auto flexible = (float) getHeight() - heights[0] - 3 * 6.0f;
            auto y = 0.0f;
            for (int l = 0; l < lane; ++l)
                y += (l == 0 ? heights[0] : flexible / 3.0f) + 6.0f;
            return { (float) labelWidth, y, (float) getWidth() - labelWidth, lane == 0 ? heights[0] : flexible / 3.0f };
        }
        int steps() const { return std::clamp (owner->settings.steps, 1, S::maxSteps); }
        float stepWidth() const { return ((float) getWidth() - labelWidth) / (float) S::maxSteps; }
        int stepAt (int x) const { return std::clamp ((int) ((float) (x - labelWidth) / stepWidth()), 0, S::maxSteps - 1); }
        int laneAt (int y) const
        {
            for (int l = 0; l < laneCount; ++l)
                if ((float) y < laneArea (l).getBottom() + 3.0f)
                    return l;
            return laneCount - 1;
        }
        static int lo (int lane) { return lane == velocity ? 1 : lane == transpose ? -24 : 5; }
        static int hi (int lane) { return lane == velocity ? 127 : lane == transpose ? 24 : 200; }
        static int value (const S::Step& st, int lane) { return lane == velocity ? st.velocity : lane == transpose ? st.transpose : st.gate; }

        void paint (juce::Graphics& g) override
        {
            static const char* names[] = { TR_NOOP ("Step"), TR_NOOP ("Velocity"), TR_NOOP ("Transpose"), TR_NOOP ("Gate") };
            const auto& s = owner->settings;
            const auto w = stepWidth();
            g.setFont (theme::font (theme::type::caption));
            for (int lane = 0; lane < laneCount; ++lane)
            {
                const auto area = laneArea (lane);
                g.setColour (theme::colour::textSecondary);
                g.drawText (tr (names[lane]), juce::Rectangle<float> (0.0f, area.getY(), labelWidth - 8.0f, area.getHeight()), juce::Justification::centredRight);
                for (int i = 0; i < S::maxSteps; ++i)
                {
                    const auto& st = s.step[(std::size_t) i];
                    const auto used = i < steps();
                    const auto alpha = used ? 1.0f : 0.25f;
                    const auto column = juce::Rectangle<float> (area.getX() + i * w, area.getY(), w, area.getHeight()).reduced (1.0f, 0.0f);
                    g.setColour ((i / 4 % 2 == 0 ? theme::colour::bg4 : theme::colour::bg3).withMultipliedAlpha (alpha));
                    g.fillRect (column);
                    if (i == playing && used)
                    {
                        g.setColour (theme::colour::accent.withAlpha (0.25f));
                        g.fillRect (column);
                    }
                    const auto colour = (st.on ? theme::colour::accent : theme::colour::textSecondary).withMultipliedAlpha (alpha * (st.on ? 1.0f : 0.4f));
                    if (lane == onOff)
                    {
                        g.setColour (colour);
                        if (st.on)
                            g.fillRoundedRectangle (column.reduced (2.0f, 3.0f), 2.0f);
                        else
                            g.drawRoundedRectangle (column.reduced (2.0f, 3.0f), 2.0f, 1.0f);
                        continue;
                    }
                    const auto v = value (st, lane);
                    const auto zeroValue = lane == transpose ? 0 : lo (lane);
                    auto yOf = [&] (int x) { return area.getY() + area.getHeight() * (float) (hi (lane) - x) / (float) (hi (lane) - lo (lane)); };
                    const auto y = yOf (v), zero = yOf (zeroValue);
                    auto bar = juce::Rectangle<float>::leftTopRightBottom (column.getX() + 1.0f, std::min (y, zero), column.getRight() - 1.0f, std::max (y, zero));
                    g.setColour (colour);
                    g.fillRect (bar.getHeight() < 2.0f ? bar.withHeight (2.0f).withY (zero - 1.0f) : bar);
                    if (lane == gate && v > 100) // (legato: past the step)
                    {
                        g.setColour (theme::colour::textPrimary.withMultipliedAlpha (alpha));
                        g.drawHorizontalLine ((int) yOf (100), column.getX(), column.getRight());
                    }
                    if (lane == transpose && v != 0 && w >= 18.0f)
                    {
                        g.setColour (theme::colour::textPrimary.withMultipliedAlpha (alpha));
                        g.drawText ((v > 0 ? "+" : "") + juce::String (v), column.withHeight (14.0f).withY (v > 0 ? zero - 14.0f : zero),
                                    juce::Justification::centred);
                    }
                }
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            dragLane = laneAt (e.y);
            lastStep = -1;
            if (dragLane == onOff)
                paintOn = ! owner->settings.step[(std::size_t) stepAt (e.x)].on;
            mouseDrag (e);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            const auto step = stepAt (e.x);
            const auto lane = dragLane;
            if (lane == onOff)
            {
                if (step == lastStep)
                    return;
                lastStep = step;
                owner->change ([step, on = paintOn] (S& s) { s.step[(std::size_t) step].on = on; });
                return;
            }
            int v;
            if (e.mods.isPopupMenu())
                v = lane == velocity ? 100 : lane == transpose ? 0 : 50;
            else
            {
                const auto area = laneArea (lane);
                const auto t = juce::jlimit (0.0f, 1.0f, (area.getBottom() - (float) e.y) / area.getHeight());
                v = juce::roundToInt (lo (lane) + t * (hi (lane) - lo (lane)));
            }
            if (value (owner->settings.step[(std::size_t) step], lane) == v)
                return;
            owner->change ([step, lane, v] (S& s) {
                auto& st = s.step[(std::size_t) step];
                (lane == velocity ? st.velocity : lane == transpose ? st.transpose : st.gate) = v;
            });
        }
    };

    std::unique_ptr<Knob> steps;
    Grid grid;
    juce::TextButton shiftLeft { "<<" }, shiftRight { ">>" }, randomize, reset;
};

class EuclidArpBody final : public ArpBody<vfx::EuclidArpSettings>
{
public:
    using S = vfx::EuclidArpSettings;

    EuclidArpBody()
    {
        for (int l = 0; l < S::layerCount; ++l)
        {
            auto& c = columns[(std::size_t) l];
            c.on.setButtonText (tr ("Rhythm {0}", { juce::String (l + 1) }));
            c.on.onClick = [this, l] { change ([l, on = columns[(std::size_t) l].on.getToggleState()] (S& s) { s.layer[(std::size_t) l].on = on; }); };
            ui::setHint (c.on, tr ("Plays this rhythm; each one walks the held notes on its own"));
            addAndMakeVisible (c.on);
            c.ring.owner = this;
            c.ring.layer = l;
            addAndMakeVisible (c.ring);
            auto layer = [this, l] () -> const S::Layer& { return settings.layer[(std::size_t) l]; };
            auto signedText = [] (double v) { return v > 0 ? "+" + juce::String ((int) v) : juce::String ((int) v); };
            auto percent = [] (double v) { return juce::String ((int) v) + " %"; };
            c.steps = knob (tr ("Steps"), 1, S::maxSteps, 8, [layer] { return layer().steps; }, [l] (S& s, int v) {
                auto& x = s.layer[(std::size_t) l];
                x.steps = v;
                x.pulses = std::min (x.pulses, v);
                x.rotation = std::min (x.rotation, v - 1);
            });
            c.pulses = knob (tr ("Pulses"), 0, S::maxSteps, 3, [layer] { return layer().pulses; },
                             [l] (S& s, int v) { s.layer[(std::size_t) l].pulses = std::min (v, s.layer[(std::size_t) l].steps); });
            c.rotation = knob (tr ("Rotate"), 0, S::maxSteps - 1, 0, [layer] { return layer().rotation; },
                               [l] (S& s, int v) { s.layer[(std::size_t) l].rotation = v % std::max (1, s.layer[(std::size_t) l].steps); });
            c.transpose = knob (tr ("Transpose"), -24, 24, 0, [layer] { return layer().transpose; },
                                [l] (S& s, int v) { s.layer[(std::size_t) l].transpose = v; }, signedText);
            c.velocity = knob (tr ("Velocity"), 1, 127, 100, [layer] { return layer().velocity; }, [l] (S& s, int v) { s.layer[(std::size_t) l].velocity = v; });
            c.accent = knob (tr ("Accent"), 0, 127, 0, [layer] { return layer().accent; }, [l] (S& s, int v) { s.layer[(std::size_t) l].accent = v; },
                             [] (double v) { return v <= 0 ? tr ("Off") : juce::String ((int) v); });
            c.gate = knob (tr ("Gate"), 5, 200, 50, [layer] { return layer().gate; }, [l] (S& s, int v) { s.layer[(std::size_t) l].gate = v; }, percent);
            ui::setHint (*c.pulses, tr ("Pulses: the hits, spread over the steps as evenly as they can be"));
            ui::setHint (*c.rotation, tr ("Rotate: the pattern starts this many steps later"));
            ui::setHint (*c.accent, tr ("Accent: the velocity of a hit on the rhythm's first step (Off: none)"));
        }
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        refreshCommon (fl);
        for (int l = 0; l < S::layerCount; ++l)
        {
            columns[(std::size_t) l].on.setToggleState (settings.layer[(std::size_t) l].on, juce::dontSendNotification);
            columns[(std::size_t) l].ring.repaint();
        }
    }

    int preferredWidth() const override { return 780; }
    int preferredHeight() const override { return 400; }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12, 4);
        layoutCommon (area.removeFromTop (40));
        area.removeFromTop (8);
        const auto w = area.getWidth() / S::layerCount;
        for (int l = 0; l < S::layerCount; ++l)
        {
            auto& c = columns[(std::size_t) l];
            auto col = area.removeFromLeft (w).reduced (6, 0);
            c.on.setBounds (col.removeFromTop (24));
            auto knobs = col.removeFromBottom (2 * 40 + 4);
            c.ring.setBounds (col.reduced (0, 4));
            const auto kw = knobs.getWidth() / 4;
            auto row1 = knobs.removeFromTop (40);
            knobs.removeFromTop (4);
            auto row2 = knobs;
            for (auto* k : { c.steps.get(), c.pulses.get(), c.rotation.get(), c.transpose.get() })
                k->setBounds (row1.removeFromLeft (kw).reduced (2, 0));
            for (auto* k : { c.velocity.get(), c.accent.get(), c.gate.get() })
                k->setBounds (row2.removeFromLeft (kw).reduced (2, 0));
        }
    }

private:
    void showPlaying (int layer, int step) override
    {
        if (layer < 0 || layer >= S::layerCount)
            return;
        auto& ring = columns[(std::size_t) layer].ring;
        if (ring.playing != step)
        {
            ring.playing = step;
            ring.repaint();
        }
    }

    // A rhythm as a ring of steps (the first at the top, clockwise), its hits filled; a click on a step makes the
    // rhythm start there (its rotation)
    struct Ring final : public juce::Component
    {
        EuclidArpBody* owner = nullptr;
        int layer = 0, playing = -1;

        void paint (juce::Graphics& g) override
        {
            const auto& x = owner->settings.layer[(std::size_t) layer];
            const auto n = std::clamp (x.steps, 1, S::maxSteps);
            const auto box = getLocalBounds().toFloat();
            const auto radius = std::min (box.getWidth(), box.getHeight()) * 0.5f - 10.0f;
            const auto centre = box.getCentre();
            const auto alpha = x.on ? 1.0f : 0.35f;
            g.setColour (theme::colour::bg4.withMultipliedAlpha (alpha));
            g.drawEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (centre), 1.5f);
            const auto dot = juce::jlimit (4.0f, 9.0f, radius * 3.0f / (float) n);
            // the hits joined: the rhythm's polygon
            juce::Path shape;
            bool first = true;
            for (int i = 0; i < n; ++i)
                if (vfx::euclidHit (n, x.pulses, x.rotation, i))
                {
                    const auto p = at (centre, radius, i, n);
                    if (first)
                        shape.startNewSubPath (p);
                    else
                        shape.lineTo (p);
                    first = false;
                }
            if (! first)
            {
                shape.closeSubPath();
                g.setColour (theme::colour::accent.withAlpha (0.15f * alpha));
                g.fillPath (shape);
                g.setColour (theme::colour::accent.withAlpha (0.5f * alpha));
                g.strokePath (shape, juce::PathStrokeType (1.0f));
            }
            for (int i = 0; i < n; ++i)
            {
                const auto p = at (centre, radius, i, n);
                const auto hit = vfx::euclidHit (n, x.pulses, x.rotation, i);
                const auto r = juce::Rectangle<float> (dot * 2.0f, dot * 2.0f).withCentre (p);
                if (i == playing && x.on)
                {
                    g.setColour (theme::colour::textPrimary);
                    g.fillEllipse (r.expanded (3.0f));
                }
                g.setColour ((hit ? (i == 0 && x.accent > 0 ? theme::colour::textPrimary : theme::colour::accent) : theme::colour::bg3).withMultipliedAlpha (alpha));
                g.fillEllipse (r);
                g.setColour (theme::colour::border.withMultipliedAlpha (alpha));
                g.drawEllipse (r, 1.0f);
            }
            g.setColour (theme::colour::textPrimary.withMultipliedAlpha (alpha));
            g.setFont (theme::font (theme::type::title, true));
            g.drawText (juce::String (x.pulses) + " / " + juce::String (n), juce::Rectangle<float> (radius, 24.0f).withCentre (centre),
                        juce::Justification::centred);
        }

        static juce::Point<float> at (juce::Point<float> centre, float radius, int i, int n)
        {
            const auto angle = juce::MathConstants<float>::twoPi * (float) i / (float) n;
            return centre + juce::Point<float> (std::sin (angle), -std::cos (angle)) * radius;
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto& x = owner->settings.layer[(std::size_t) layer];
            const auto n = std::clamp (x.steps, 1, S::maxSteps);
            const auto box = getLocalBounds().toFloat();
            const auto radius = std::min (box.getWidth(), box.getHeight()) * 0.5f - 10.0f;
            int best = -1;
            float distance = 1e9f;
            for (int i = 0; i < n; ++i)
                if (const auto d = at (box.getCentre(), radius, i, n).getDistanceFrom (e.position); d < distance)
                    distance = d, best = i;
            if (best < 0 || distance > 16.0f)
                return;
            // the rhythm starts at the clicked step: the rotation that puts the pattern's first hit there
            const auto l = layer;
            owner->change ([l, best] (S& s) {
                auto& y = s.layer[(std::size_t) l];
                const auto steps = std::max (1, y.steps);
                y.rotation = (steps - best % steps) % steps;
            });
        }
    };

    struct Column
    {
        juce::ToggleButton on;
        Ring ring;
        std::unique_ptr<Knob> steps, pulses, rotation, transpose, velocity, accent, gate;
    };
    std::array<Column, S::layerCount> columns;
};

// The standard mode is the same scheduler with one always-on, untransposed step.
class StandardArpBody final : public ArpBody<vfx::StepArpSettings>
{
public:
    using S = vfx::StepArpSettings;
    StandardArpBody()
    {
        velocity = knob (tr ("Velocity"), 1, 127, 100, [this] { return settings.step[0].velocity; },
                         [] (S& s, int v) { s.step[0].velocity = v; });
        gate = knob (tr ("Gate"), 5, 200, 50, [this] { return settings.step[0].gate; },
                     [] (S& s, int v) { s.step[0].gate = v; }, [] (double v) { return juce::String ((int) v) + " %"; });
    }

    void refresh (const std::vector<std::uint8_t>& fl) override { refreshCommon (fl); }
    int preferredWidth() const override { return 800; }
    int preferredHeight() const override { return 110; }
    void resized() override
    {
        auto area = getLocalBounds().reduced (12, 4);
        layoutCommon (area.removeFromTop (40));
        area.removeFromTop (8);
        auto row = area.removeFromTop (40);
        velocity->setBounds (row.removeFromLeft (72));
        row.removeFromLeft (8);
        gate->setBounds (row.removeFromLeft (72));
    }

private:
    void showPlaying (int, int) override {}
    std::unique_ptr<Knob> velocity, gate;
};

class UnifiedArpBody final : public Body
{
public:
    using S = vfx::ArpeggiatorSettings;
    UnifiedArpBody()
    {
        enabled.setClickingTogglesState (false);
        enabled.onClick = [this] {
            if (edit) edit ([] (std::vector<std::uint8_t>& fl) {
                if (auto s = vfx::parseArpeggiator (fl)) { s->enabled = ! s->enabled; fl = vfx::writeArpeggiator (*s); }
            });
        };
        addAndMakeVisible (enabled);
        static const char* names[] = { TR_NOOP ("Standard"), TR_NOOP ("Step"), TR_NOOP ("Euclidean") };
        for (int i = 0; i < S::modeCount; ++i)
        {
            auto& button = modes[(std::size_t) i];
            button.setButtonText (tr (names[i]));
            button.setClickingTogglesState (false);
            button.setWantsKeyboardFocus (false);
            button.onClick = [this, i] {
                const auto next = (S::Mode) i;
                if (next == settings.mode)
                    return;
                vfx::switchArpeggiatorMode (settings, next);
                refresh (vfx::writeArpeggiator (settings));
                if (edit)
                    edit ([next] (std::vector<std::uint8_t>& fl) {
                        auto s = vfx::parseArpeggiator (fl).value_or (vfx::defaultArpeggiator());
                        vfx::switchArpeggiatorMode (s, next);
                        fl = vfx::writeArpeggiator (s);
                    });
            };
            addAndMakeVisible (button);
        }
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        settings = vfx::parseArpeggiator (fl).value_or (vfx::defaultArpeggiator());
        enabled.setButtonText (settings.enabled ? tr ("Enabled") : tr ("Bypassed"));
        enabled.setToggleState (settings.enabled, juce::dontSendNotification);
        for (int i = 0; i < S::modeCount; ++i)
            modes[(std::size_t) i].setToggleState (i == settings.mode, juce::dontSendNotification);
        if (! child || displayed != settings.mode)
        {
            child.reset();
            displayed = settings.mode;
            if (displayed == S::standard)
                child = std::make_unique<StandardArpBody>();
            else if (displayed == S::step)
                child = std::make_unique<StepArpBody>();
            else
                child = std::make_unique<EuclidArpBody>();
            child->running = [this] { return running ? running() : std::shared_ptr<Instrument>(); };
            const auto bank = displayed;
            child->edit = [this, bank] (Body::Edit change) {
                if (edit)
                    edit ([bank, change] (std::vector<std::uint8_t>& fl) {
                        auto s = vfx::parseArpeggiator (fl).value_or (vfx::defaultArpeggiator());
                        if (s.mode != bank)
                            return;
                        if (bank == S::euclidean)
                        {
                            auto bytes = vfx::writeEuclidArp (s.rhythm);
                            change (bytes);
                            s.rhythm = vfx::parseEuclidArp (bytes).value_or (s.rhythm);
                        }
                        else
                        {
                            auto& target = bank == S::standard ? s.basic : s.pattern;
                            auto bytes = vfx::writeStepArp (target);
                            change (bytes);
                            target = vfx::parseStepArp (bytes).value_or (target);
                        }
                        fl = vfx::writeArpeggiator (s);
                    });
            };
            addAndMakeVisible (*child);
            resized();
        }
        child->refresh (displayed == S::euclidean ? vfx::writeEuclidArp (settings.rhythm)
                                                 : vfx::writeStepArp (displayed == S::standard ? settings.basic : settings.pattern));
    }

    int preferredWidth() const override { return 940; }
    int preferredHeight() const override { return 436; }
    void resized() override
    {
        auto area = getLocalBounds();
        auto row = area.removeFromTop (34).reduced (12, 3);
        enabled.setBounds (row.removeFromLeft (108)); row.removeFromLeft (6);
        for (auto& button : modes)
        {
            button.setBounds (row.removeFromLeft (110));
            row.removeFromLeft (6);
        }
        if (child)
            child->setBounds (area.removeFromTop (std::min (area.getHeight(), child->preferredHeight())));
    }
private:
    S settings = vfx::defaultArpeggiator();
    S::Mode displayed = S::standard;
    juce::TextButton enabled;
    std::array<juce::TextButton, S::modeCount> modes;
    std::unique_ptr<Body> child;
};

class NoteRangeBody final : public Body
{
public:
    using S = vfx::NoteRangeSettings;
    NoteRangeBody()
    {
        auto keyText = [] (double v) { return keyName ((int) v) + " (" + juce::String ((int) v) + ")"; };
        low = std::make_unique<Knob> (intSpec (tr ("Lowest note"), 0, 127, 48, keyText),
                                      [this] { return (double) settings.low; }, [this] (double v) {
            change ([v = (int) v] (S& s) {
                s.low = std::min (v, s.fold ? 116 : 127);
                s.high = std::max (s.high, s.low + (s.fold ? 11 : 0));
            });
        });
        high = std::make_unique<Knob> (intSpec (tr ("Highest note"), 0, 127, 71, keyText),
                                       [this] { return (double) settings.high; }, [this] (double v) {
            change ([v = (int) v] (S& s) {
                s.high = std::max (v, s.fold ? 11 : 0);
                s.low = std::min (s.low, s.high - (s.fold ? 11 : 0));
            });
        });
        low->box = high->box = true;
        low->caption = tr ("Lowest note");
        high->caption = tr ("Highest note");
        addAndMakeVisible (*low);
        addAndMakeVisible (*high);

        enabled.onClick = [this] { change ([] (S& s) { s.enabled = ! s.enabled; }); };
        addAndMakeVisible (enabled);
        block.setButtonText (tr ("Block notes"));
        fold.setButtonText (tr ("Fold notes"));
        one.setButtonText (tr ("1 octave"));
        two.setButtonText (tr ("2 octaves"));
        for (auto* b : { &block, &fold, &one, &two })
        {
            b->setWantsKeyboardFocus (false);
            addAndMakeVisible (*b);
        }
        block.onClick = [this] { change ([] (S& s) { s.fold = false; }); };
        fold.onClick = [this] { change ([] (S& s) {
            s.fold = true;
            s.low = std::min (s.low, 116);
            s.high = std::max (s.high, s.low + 11);
        }); };
        one.onClick = [this] { octaveRange (1); };
        two.onClick = [this] { octaveRange (2); };
        ui::setHint (block, tr ("Block notes outside the range"));
        ui::setHint (fold, tr ("Fold notes into the range by whole octaves"));
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        settings = vfx::parseNoteRange (fl).value_or (S {});
        enabled.setButtonText (settings.enabled ? tr ("Enabled") : tr ("Bypassed"));
        enabled.setToggleState (settings.enabled, juce::dontSendNotification);
        block.setToggleState (! settings.fold, juce::dontSendNotification);
        fold.setToggleState (settings.fold, juce::dontSendNotification);
        one.setToggleState (settings.high - settings.low + 1 == 12, juce::dontSendNotification);
        two.setToggleState (settings.high - settings.low + 1 == 24, juce::dontSendNotification);
        low->repaint();
        high->repaint();
    }

    int preferredWidth() const override { return 700; }
    int preferredHeight() const override { return 112; }
    void resized() override
    {
        auto area = getLocalBounds().reduced (14, 8);
        auto top = area.removeFromTop (28);
        enabled.setBounds (top.removeFromLeft (108)); top.removeFromLeft (6);
        for (auto* b : { &block, &fold, &one, &two })
        {
            b->setBounds (top.removeFromLeft (108));
            top.removeFromLeft (6);
        }
        area.removeFromTop (8);
        auto bottom = area.removeFromTop (40);
        low->setBounds (bottom.removeFromLeft (140));
        bottom.removeFromLeft (8);
        high->setBounds (bottom.removeFromLeft (140));
    }

private:
    void change (std::function<void (S&)> f)
    {
        f (settings);
        refresh (vfx::writeNoteRange (settings));
        if (edit)
            edit ([f] (std::vector<std::uint8_t>& fl) {
                auto s = vfx::parseNoteRange (fl).value_or (S {});
                f (s);
                fl = vfx::writeNoteRange (s);
            });
    }
    void octaveRange (int count)
    {
        change ([count] (S& s) {
            s.low = std::min (s.low, 128 - count * 12);
            s.high = s.low + count * 12 - 1;
        });
    }

    S settings;
    juce::TextButton enabled, block, fold, one, two;
    std::unique_ptr<Knob> low, high;
};

// Native V2 pitch effects use the same editor/state contract as the other VFX.
// Changes are applied locally first, then to the authoritative project state.
template <typename S>
class NativePitchBody : public Body
{
public:
    NativePitchBody()
    {
        initButton (enabled, tr ("Enabled"), [this] { change ([] (S& s) { s.enabled = ! s.enabled; }); });
        ui::setHint (enabled, tr ("Enable or bypass this note effect"));
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        settings = parse (fl).value_or (S {});
        enabled.setToggleState (settings.enabled, juce::dontSendNotification);
        enabled.setButtonText (settings.enabled ? tr ("Enabled") : tr ("Bypassed"));
        refreshControls();
        repaint();
    }

protected:
    virtual void refreshControls() = 0;
    S settings;
    juce::TextButton enabled;

    static auto parse (const std::vector<std::uint8_t>& fl)
    {
        if constexpr (std::is_same_v<S, vfx::NoteTransposeSettings>)
            return vfx::parseNoteTranspose (fl);
        else if constexpr (std::is_same_v<S, vfx::ScaleQuantizerSettings>)
            return vfx::parseScaleQuantizer (fl);
        else
            return vfx::parsePitchMap (fl);
    }
    static auto write (const S& s)
    {
        if constexpr (std::is_same_v<S, vfx::NoteTransposeSettings>)
            return vfx::writeNoteTranspose (s);
        else if constexpr (std::is_same_v<S, vfx::ScaleQuantizerSettings>)
            return vfx::writeScaleQuantizer (s);
        else
            return vfx::writePitchMap (s);
    }

    void change (std::function<void (S&)> f)
    {
        auto updated = settings;
        f (updated);
        if (updated == settings)
            return;
        refresh (write (updated));
        if (edit)
            edit ([f] (std::vector<std::uint8_t>& fl) {
                auto s = parse (fl).value_or (S {});
                f (s);
                fl = write (s);
            });
    }
    void initButton (juce::TextButton& b, const juce::String& name, std::function<void()> action)
    {
        b.setButtonText (name);
        b.setWantsKeyboardFocus (false);
        b.setClickingTogglesState (false);
        b.onClick = std::move (action);
        addAndMakeVisible (b);
    }
    void initLabel (juce::Label& l, const juce::String& text)
    {
        l.setText (text, juce::dontSendNotification);
        l.setFont (theme::font (theme::type::small));
        addAndMakeVisible (l);
    }
    template <std::size_t N>
    static void layoutButtons (juce::Rectangle<int> row, std::array<juce::TextButton, N>& buttons)
    {
        for (std::size_t i = 0; i < N; ++i)
        {
            auto cell = row.removeFromLeft (row.getWidth() / (int) (N - i));
            buttons[i].setBounds (cell.reduced (2, 1));
        }
    }
    static juce::String signedText (double value)
    {
        const auto v = (int) std::lround (value);
        return (v > 0 ? "+" : "") + juce::String (v);
    }
};

class NoteTransposeBody final : public NativePitchBody<vfx::NoteTransposeSettings>
{
public:
    using S = vfx::NoteTransposeSettings;
    NoteTransposeBody()
    {
        amount = std::make_unique<Knob> (intSpec (tr ("Semitones"), -127, 127, 0, signedText),
                                         [this] { return (double) settings.semitones; }, [this] (double v) {
            change ([v = (int) std::lround (v)] (S& s) { s.semitones = std::clamp (v, -127, 127); });
        });
        amount->caption = tr ("Semitones");
        amount->box = true;
        addAndMakeVisible (*amount);
        ui::setHint (*amount, tr ("Notes outside MIDI range are blocked"));
        static constexpr int values[] = { -12, -1, 0, 1, 12 };
        for (int i = 0; i < 5; ++i)
        {
            const auto v = values[i];
            initButton (steps[(std::size_t) i], v == 0 ? tr ("Reset") : signedText (v), [this, v] {
                change ([v] (S& s) { s.semitones = v == 0 ? 0 : std::clamp (s.semitones + v, -127, 127); });
            });
        }
        ui::setHint (steps.front(), tr ("Octave down"));
        ui::setHint (steps.back(), tr ("Octave up"));
    }

    int preferredWidth() const override { return 700; }
    int preferredHeight() const override { return 120; }
    void resized() override
    {
        auto area = getLocalBounds().reduced (14, 8);
        enabled.setBounds (area.removeFromTop (28).removeFromLeft (112));
        area.removeFromTop (8);
        auto row = area.removeFromTop (42);
        amount->setBounds (row.removeFromLeft (138));
        row.removeFromLeft (10);
        layoutButtons (row.withSizeKeepingCentre (row.getWidth(), 30), steps);
    }

private:
    void refreshControls() override { amount->repaint(); }
    std::unique_ptr<Knob> amount;
    std::array<juce::TextButton, 5> steps;
};

class ScaleQuantizerBody final : public NativePitchBody<vfx::ScaleQuantizerSettings>
{
public:
    using S = vfx::ScaleQuantizerSettings;
    ScaleQuantizerBody()
    {
        initButton (follow, tr ("Follow project key"), [this] { change ([] (S& s) { s.followProjectKey = ! s.followProjectKey; }); });
        ui::setHint (follow, tr ("Use the project key for new notes; the local scale remains the fallback"));
        initButton (nearest, tr ("Nearest note"), [this] { change ([] (S& s) { s.block = false; }); });
        initButton (block, tr ("Block notes"), [this] { change ([] (S& s) { s.block = true; }); });
        initButton (lower, tr ("Lower on tie"), [this] { change ([] (S& s) { s.preferHigher = false; }); });
        initButton (higher, tr ("Higher on tie"), [this] { change ([] (S& s) { s.preferHigher = true; }); });
        ui::setHint (lower, tr ("If two scale notes are equally close, choose the lower one"));
        ui::setHint (higher, tr ("If two scale notes are equally close, choose the higher one"));
        initLabel (rootLabel, tr ("Root"));
        initLabel (notesLabel, tr ("Allowed notes"));
        initLabel (scalesLabel, tr ("Scales"));
        for (int i = 0; i < 12; ++i)
        {
            initButton (roots[(std::size_t) i], pitchClassName (i), [this, i] { change ([i] (S& s) { s.root = i; }); });
            initButton (notes[(std::size_t) i], pitchClassName (i), [this, i] {
                change ([i] (S& s) {
                    const auto bit = (std::uint16_t) (1u << i);
                    const auto next = (std::uint16_t) (s.mask ^ bit);
                    if (next != 0) s.mask = next; // a scale must contain at least one note
                });
            });
        }
        const auto& choices = vfx::scaleChoices();
        for (std::size_t i = 0; i < choices.size(); ++i)
        {
            const auto& c = choices[i];
            initButton (scales[i / 4][i % 4], tr (c.name), [this, mask = c.mask] { change ([mask] (S& s) { s.mask = mask; }); });
        }
    }

    int preferredWidth() const override { return 900; }
    int preferredHeight() const override { return 264; }
    void resized() override
    {
        auto area = getLocalBounds().reduced (14, 8);
        auto top = area.removeFromTop (30);
        for (auto* b : { &enabled, &nearest, &block, &lower, &higher })
            b->setBounds (top.removeFromLeft (126).reduced (2, 1));
        follow.setBounds (top.removeFromLeft (210).reduced (2, 1));
        area.removeFromTop (8);
        auto row = area.removeFromTop (30);
        rootLabel.setBounds (row.removeFromLeft (116));
        layoutButtons (row, roots);
        row = area.removeFromTop (30);
        notesLabel.setBounds (row.removeFromLeft (116));
        layoutButtons (row, notes);
        area.removeFromTop (8);
        for (std::size_t i = 0; i < scales.size(); ++i)
        {
            row = area.removeFromTop (30);
            auto caption = row.removeFromLeft (116);
            if (i == 0) scalesLabel.setBounds (caption);
            layoutButtons (row, scales[i]);
        }
    }

private:
    void refreshControls() override
    {
        follow.setToggleState (settings.followProjectKey, juce::dontSendNotification);
        rootLabel.setText (settings.followProjectKey ? tr ("Fallback root") : tr ("Root"), juce::dontSendNotification);
        notesLabel.setText (settings.followProjectKey ? tr ("Fallback notes") : tr ("Allowed notes"), juce::dontSendNotification);
        nearest.setToggleState (! settings.block, juce::dontSendNotification);
        block.setToggleState (settings.block, juce::dontSendNotification);
        lower.setToggleState (! settings.preferHigher, juce::dontSendNotification);
        higher.setToggleState (settings.preferHigher, juce::dontSendNotification);
        lower.setEnabled (! settings.block);
        higher.setEnabled (! settings.block);
        for (int i = 0; i < 12; ++i)
        {
            roots[(std::size_t) i].setToggleState (i == settings.root, juce::dontSendNotification);
            const auto bit = (std::uint16_t) (1u << i);
            auto& note = notes[(std::size_t) i];
            note.setButtonText (pitchClassName (settings.root + i));
            note.setToggleState ((settings.mask & bit) != 0, juce::dontSendNotification);
            note.setEnabled (settings.mask != bit); // cannot remove the final allowed note
        }
        const auto& choices = vfx::scaleChoices();
        for (std::size_t i = 0; i < choices.size(); ++i)
            scales[i / 4][i % 4].setToggleState (choices[i].mask == settings.mask, juce::dontSendNotification);
    }
    juce::TextButton nearest, block, lower, higher, follow;
    juce::Label rootLabel, notesLabel, scalesLabel;
    std::array<juce::TextButton, 12> roots, notes;
    std::array<std::array<juce::TextButton, 4>, 4> scales;
};

class PitchMapBody final : public NativePitchBody<vfx::PitchMapSettings>
{
public:
    using S = vfx::PitchMapSettings;
    PitchMapBody()
    {
        initButton (reset, tr ("Reset map"), [this] { change ([] (S& s) { s.offsets.fill (0); s.mask = 0x0fff; }); });
        initButton (allOn, tr ("All notes on"), [this] { change ([] (S& s) { s.mask = 0x0fff; }); });
        initLabel (rootLabel, tr ("Root"));
        initLabel (fromLabel, tr ("Input notes"));
        initLabel (toLabel, tr ("Output / offset"));
        for (int i = 0; i < 12; ++i)
        {
            const auto index = (std::size_t) i;
            initButton (roots[index], pitchClassName (i), [this, i] { change ([i] (S& s) { s.root = i; }); });
            initButton (inputs[index], pitchClassName (i), [this, i] {
                change ([i] (S& s) { s.mask = (std::uint16_t) (s.mask ^ (1u << i)); });
            });
            amounts[index] = std::make_unique<Knob> (intSpec (tr ("Semitones"), -24, 24, 0, signedText),
                                                    [this, index] { return (double) settings.offsets[index]; },
                                                    [this, index] (double v) {
                change ([index, v = (int) std::lround (v)] (S& s) { s.offsets[index] = std::clamp (v, -24, 24); });
            });
            amounts[index]->box = true;
            addAndMakeVisible (*amounts[index]);
            ui::setHint (*amounts[index], tr ("Offset in semitones for this input pitch class"));
        }
    }

    int preferredWidth() const override { return 1000; }
    int preferredHeight() const override { return 182; }
    void resized() override
    {
        auto area = getLocalBounds().reduced (14, 8);
        auto top = area.removeFromTop (30);
        for (auto* b : { &enabled, &reset, &allOn })
            b->setBounds (top.removeFromLeft (132).reduced (2, 1));
        area.removeFromTop (8);
        auto row = area.removeFromTop (30);
        rootLabel.setBounds (row.removeFromLeft (116));
        layoutButtons (row, roots);
        area.removeFromTop (6);
        row = area.removeFromTop (30);
        fromLabel.setBounds (row.removeFromLeft (116));
        layoutButtons (row, inputs);
        row = area.removeFromTop (42);
        toLabel.setBounds (row.removeFromLeft (116));
        for (std::size_t i = 0; i < amounts.size(); ++i)
            amounts[i]->setBounds (row.removeFromLeft (row.getWidth() / (int) (amounts.size() - i)).reduced (2, 1));
    }

private:
    void refreshControls() override
    {
        for (int i = 0; i < 12; ++i)
        {
            const auto index = (std::size_t) i;
            const auto on = (settings.mask & (1u << i)) != 0;
            roots[index].setToggleState (i == settings.root, juce::dontSendNotification);
            inputs[index].setButtonText (pitchClassName (settings.root + i));
            inputs[index].setToggleState (on, juce::dontSendNotification);
            amounts[index]->caption = on ? pitchClassName (settings.root + i + settings.offsets[index]) : tr ("Off");
            amounts[index]->repaint();
        }
    }
    juce::TextButton reset, allOn;
    juce::Label rootLabel, fromLabel, toLabel;
    std::array<juce::TextButton, 12> roots, inputs;
    std::array<std::unique_ptr<Knob>, 12> amounts;
};

// One direct-control editor for the V3 timing effects. Only the controls
// relevant to the selected device are constructed and shown.
class NoteTimingBody final : public Body
{
public:
    using S = vfx::NoteTimingSettings;
    explicit NoteTimingBody (vfx::Kind kind) : which (kind), settings (vfx::defaultNoteTiming (kind))
    {
        initButton (enabled, tr ("Enabled"), [this] { change ([] (S& st) { st.enabled = ! st.enabled; }); });
        ui::setHint (enabled, tr ("Enable or bypass this note effect"));

        if (timeEffect())
        {
            initButton (units[0], tr ("Milliseconds"), [this] { change ([] (S& st) { st.unit = S::milliseconds; }); });
            initButton (units[1], tr ("Tempo sync"), [this] { change ([] (S& st) { st.unit = S::tempoSync; }); });
            auto name = which == vfx::Kind::noteLength ? tr ("Note duration") : tr ("Delay time");
            time = knob (name, 0, 4000, 125, &S::timeMs, msText);
        }
        if (which == vfx::Kind::noteLength)
        {
            static const char* names[] = { TR_NOOP ("Fixed length"), TR_NOOP ("Maximum length"), TR_NOOP ("Minimum length") };
            for (int i = 0; i < 3; ++i)
                initButton (lengthModes[(std::size_t) i], tr (names[i]), [this, i] { change ([i] (S& st) { st.lengthMode = i; }); });
            ui::setHint (lengthModes[0], tr ("Hold every note for the selected duration"));
            ui::setHint (lengthModes[1], tr ("End at the key release or the selected maximum duration, whichever comes first"));
            ui::setHint (lengthModes[2], tr ("Keep each note at least this long, without shortening longer notes"));
        }
        if (timeEffect() || which == vfx::Kind::noteRepeat)
            for (int i = 0; i < vfx::arpRateCount; ++i)
            {
                auto& b = divisions[(std::size_t) i];
                initButton (b, vfx::arpRateName (i), [this, i] { change ([i] (S& st) { st.division = i; }); });
                ui::setHint (b, tr ("Rate: the length of a step (T: triplet, D: dotted)"));
            }
        if (which == vfx::Kind::noteRepeat)
        {
            gate = knob (tr ("Gate"), 1, 100, 50, &S::gate, percentText);
            repeats = knob (tr ("Repeat count"), 0, 32, 0, &S::repeats, [] (double v) {
                return (int) v == 0 ? tr ("While held") : juce::String ((int) v);
            });
            ui::setHint (*repeats, tr ("Total attacks including the first; zero repeats while held"));
        }
        if (which == vfx::Kind::humanize)
        {
            jitter = knob (tr ("Timing jitter"), 0, 100, 10, &S::jitterMs, msText);
            velocity = knob (tr ("Velocity jitter"), 0, 100, 10, &S::velocityJitter, percentText);
            seed = knob (tr ("Seed"), 1, 65535, 1, &S::seed, nullptr);
            ui::setHint (*jitter, tr ("Random additional note delay; the note duration is preserved"));
            ui::setHint (*velocity, tr ("Random velocity variation relative to the played velocity"));
        }
        if (which == vfx::Kind::noteChance)
        {
            probability = knob (tr ("Probability"), 0, 100, 50, &S::probability, percentText);
            seed = knob (tr ("Seed"), 1, 65535, 1, &S::seed, nullptr);
            for (std::size_t i = 0; i < chances.size(); ++i)
            {
                const auto percent = (int) i * 25;
                initButton (chances[i], percentText (percent), [this, percent] { change ([percent] (S& st) { st.probability = percent; }); });
            }
        }
        if (seed)
            ui::setHint (*seed, tr ("Repeatable random sequence; changing the seed changes the pattern"));
    }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        settings = vfx::parseNoteTiming (which, fl).value_or (vfx::defaultNoteTiming (which));
        enabled.setToggleState (settings.enabled, juce::dontSendNotification);
        enabled.setButtonText (settings.enabled ? tr ("Enabled") : tr ("Bypassed"));
        if (timeEffect())
            for (int i = 0; i < 2; ++i)
                units[(std::size_t) i].setToggleState (i == settings.unit, juce::dontSendNotification);
        if (which == vfx::Kind::noteLength)
            for (int i = 0; i < 3; ++i)
                lengthModes[(std::size_t) i].setToggleState (i == settings.lengthMode, juce::dontSendNotification);
        if (timeEffect() || which == vfx::Kind::noteRepeat)
            for (int i = 0; i < vfx::arpRateCount; ++i)
                divisions[(std::size_t) i].setToggleState (i == settings.division, juce::dontSendNotification);
        if (which == vfx::Kind::noteChance)
            for (std::size_t i = 0; i < chances.size(); ++i)
                chances[i].setToggleState ((int) i * 25 == settings.probability, juce::dontSendNotification);
        for (auto* k : { time.get(), gate.get(), repeats.get(), jitter.get(), velocity.get(), probability.get(), seed.get() })
            if (k) k->repaint();
        resized();
        repaint();
    }

    int preferredWidth() const override { return which == vfx::Kind::noteLength ? 960 : 780; }
    int preferredHeight() const override
    {
        return timeEffect() || which == vfx::Kind::noteRepeat ? 176 : 120;
    }
    void resized() override
    {
        auto area = getLocalBounds().reduced (14, 8);
        auto top = area.removeFromTop (30);
        enabled.setBounds (top.removeFromLeft (108).reduced (2, 1));
        top.removeFromLeft (6);
        if (which == vfx::Kind::noteLength)
            for (auto& b : lengthModes)
                b.setBounds (top.removeFromLeft (132).reduced (2, 1));
        if (timeEffect())
            for (auto& b : units)
                b.setBounds (top.removeFromLeft (132).reduced (2, 1));
        area.removeFromTop (6);

        const bool sync = which == vfx::Kind::noteRepeat || (timeEffect() && settings.unit == S::tempoSync);
        if (timeEffect() || which == vfx::Kind::noteRepeat)
        {
            for (auto& b : divisions) b.setVisible (sync);
            if (sync)
            {
                auto row = area.removeFromTop (28);
                for (int i = 0; i < 7; ++i)
                    divisions[(std::size_t) i].setBounds (row.removeFromLeft (row.getWidth() / (7 - i)).reduced (2, 1));
                row = area.removeFromTop (28);
                // The second row uses the same cell width, with one empty cell.
                const auto width = row.getWidth() / 7;
                for (int i = 7; i < vfx::arpRateCount; ++i)
                    divisions[(std::size_t) i].setBounds (row.removeFromLeft (width).reduced (2, 1));
                area.removeFromTop (6);
            }
        }
        if (time) time->setVisible (! sync);
        auto values = area.removeFromTop (44);
        for (auto* k : { time.get(), gate.get(), repeats.get(), jitter.get(), velocity.get(), probability.get(), seed.get() })
            if (k && k->isVisible())
                k->setBounds (values.removeFromLeft (150).reduced (3, 0));
        if (which == vfx::Kind::noteChance)
        {
            values = values.withSizeKeepingCentre (values.getWidth(), 30);
            for (std::size_t i = 0; i < chances.size(); ++i)
                chances[i].setBounds (values.removeFromLeft (values.getWidth() / (int) (chances.size() - i)).reduced (2, 1));
        }
    }

private:
    bool timeEffect() const noexcept { return which == vfx::Kind::noteLength || which == vfx::Kind::noteDelay; }

    static juce::String msText (double v) { return juce::String ((int) std::lround (v)) + " ms"; }
    static juce::String percentText (double v) { return juce::String ((int) std::lround (v)) + "%"; }

    void initButton (juce::TextButton& b, const juce::String& name, std::function<void()> action)
    {
        b.setButtonText (name);
        b.setClickingTogglesState (false);
        b.setWantsKeyboardFocus (false);
        b.onClick = std::move (action);
        addAndMakeVisible (b);
    }
    std::unique_ptr<Knob> knob (const juce::String& name, int lo, int hi, int def, int S::* field,
                                std::function<juce::String (double)> text)
    {
        auto k = std::make_unique<Knob> (intSpec (name, lo, hi, def, std::move (text)),
                                         [this, field] { return (double) (settings.*field); },
                                         [this, field, lo, hi] (double v) {
            change ([field, n = std::clamp ((int) std::lround (v), lo, hi)] (S& st) { st.*field = n; });
        });
        k->caption = name;
        k->box = true;
        addAndMakeVisible (*k);
        return k;
    }
    void change (std::function<void (S&)> f)
    {
        auto updated = settings;
        f (updated);
        if (updated == settings) return;
        refresh (vfx::writeNoteTiming (which, updated));
        if (edit)
            edit ([kind = which, f] (std::vector<std::uint8_t>& fl) {
                auto s = vfx::parseNoteTiming (kind, fl).value_or (vfx::defaultNoteTiming (kind));
                f (s);
                fl = vfx::writeNoteTiming (kind, s);
            });
    }
    const vfx::Kind which;
    S settings;
    juce::TextButton enabled;
    std::array<juce::TextButton, 2> units;
    std::array<juce::TextButton, 3> lengthModes;
    std::array<juce::TextButton, vfx::arpRateCount> divisions;
    std::array<juce::TextButton, 5> chances;
    std::unique_ptr<Knob> time, gate, repeats, jitter, velocity, probability, seed;
};

// Dedicated direct-control body shared by the six native V5 devices.
// Use the exact same descriptors and state mutation path as dashboard pins.
namespace gen = vfx::performance;
class GenerativeBody final : public Body
{
    struct Cell
    {
        gen::Parameter parameter;
        std::unique_ptr<Knob> knob;
        std::unique_ptr<juce::TextButton> button;
    };
public:
    explicit GenerativeBody (vfx::Kind kind)
        : state { kind, 0, vfx::defaultState (kind), 0 }
    {
        for (const auto p : gen::parameters (kind))
        {
            Cell cell { p, {}, {} };
            const auto label = parameterName (p);
            if (p.toggle)
            {
                cell.button = std::make_unique<juce::TextButton>();
                cell.button->setClickingTogglesState (false);
                cell.button->setWantsKeyboardFocus (false);
                cell.button->onClick = [this, p] { change (p, current (p) > 0.5f ? 0.0f : 1.0f); };
                addAndMakeVisible (*cell.button);
            }
            else
            {
                const auto initial = gen::actual (p, current (p));
                cell.knob = std::make_unique<Knob> (
                    intSpec (label, p.lo, p.hi, initial, [p] (double v) {
                        return parameterText (p, gen::normalized (p, (int) std::lround (v)));
                    }),
                    [this, p] { return (double) gen::actual (p, current (p)); },
                    [this, p] (double v) { change (p, gen::normalized (p, (int) std::lround (v))); });
                cell.knob->caption = label;
                cell.knob->box = true;
                addAndMakeVisible (*cell.knob);
            }
            cells.push_back (std::move (cell));
        }
        refresh (state.fl);
    }
    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        // Invalid external state does not become an editable arbitrary blob;
        // the Default preset is available for repairing it.
        state.fl = fl;
        const auto harmony = vfx::parseNoteGenerative (state.kind, state.fl);
        const auto modulation = vfx::isNativeModulationEffect (state.kind) ? vfx::parseModulation (state.kind, state.fl) : std::nullopt;
        valid = harmony.has_value() || modulation.has_value();
        const bool chord = state.kind == vfx::Kind::chordGenerator;
        const bool diatonic = harmony && harmony->diatonicChord;
        for (auto& cell : cells)
        {
            const auto p = cell.parameter;
            const bool fixedOnly = p.id == gen::chordType;
            const bool scaleOnly = p.id == gen::chordVoices || p.id == gen::followProjectKey
                || p.id == gen::root || p.id == gen::scaleChoice || p.id == gen::block;
            const bool modulationActive = ! modulation || ((p.id != gen::modRate || ! modulation->sync)
                && (p.id != gen::division || modulation->sync)
                && (p.id < gen::modStep1 || p.id > gen::modStep16 || p.id - gen::modStep1 < modulation->stepCount));
            const bool editable = valid && modulationActive && (! chord || ((! fixedOnly || ! diatonic) && (! scaleOnly || diatonic)));
            if (cell.button)
            {
                const bool on = current (p) > 0.5f;
                cell.button->setToggleState (on, juce::dontSendNotification);
                cell.button->setButtonText (p.id == gen::enabled ? (on ? tr ("Enabled") : tr ("Bypassed"))
                    : parameterName (p) + ": " + (on ? tr ("On") : tr ("Off")));
                cell.button->setEnabled (editable);
            }
            if (cell.knob)
            {
                cell.knob->setEnabled (editable);
                cell.knob->repaint();
            }
        }
        repaint();
    }
    int preferredWidth() const override { return 800; }
    int preferredHeight() const override { return 18 + 52 * (((int) cells.size() + 2) / 3); }
    void resized() override
    {
        auto area = getLocalBounds().reduced (12, 8);
        const int width = area.getWidth() / 3;
        for (std::size_t i = 0; i < cells.size(); ++i)
        {
            auto box = juce::Rectangle<int> (area.getX() + (int) (i % 3) * width, area.getY() + (int) (i / 3) * 52,
                                              width, 48).reduced (4, 2);
            if (cells[i].knob) cells[i].knob->setBounds (box);
            if (cells[i].button) cells[i].button->setBounds (box.withSizeKeepingCentre (box.getWidth(), 30));
        }
    }

private:
    static juce::String parameterName (gen::Parameter p)
    {
        // Mark the new labels explicitly for the translation extractor.
        switch (p.id)
        {
            case gen::chordType: return tr ("Chord type");
            case gen::inversion: return tr ("Inversion");
            case gen::chordSpread: return tr ("Chord spread");
            case gen::scaleChoice: return tr ("Scale");
            case gen::degrees: return tr ("Scale degrees");
            case gen::echoDry: return tr ("Dry note");
            case gen::echoTaps: return tr ("Echo taps");
            case gen::echoDecay: return tr ("Echo decay");
            case gen::echoGate: return tr ("Echo gate");
            case gen::echoPitchStep: return tr ("Echo pitch step");
            case gen::velocityGain: return tr ("Velocity gain");
            case gen::velocityOffset: return tr ("Velocity offset");
            case gen::velocityMin: return tr ("Minimum velocity");
            case gen::velocityMax: return tr ("Maximum velocity");
            case gen::compression: return tr ("Compression");
            case gen::accentEvery: return tr ("Accent interval");
            case gen::accentAmount: return tr ("Accent amount");
            case gen::voiceCount: return tr ("Voice limit");
            case gen::voicePriority: return tr ("Priority");
            case gen::alternateMode: return tr ("Alternator mode");
            case gen::cycleLength: return tr ("Cycle length");
            case gen::pitchStep: return tr ("Pitch step");
            case gen::channelStep: return tr ("MIDI channel step");
            case gen::followProjectKey: return tr ("Follow project key");
            case gen::diatonicChord: return tr ("Diatonic chord");
            case gen::chordVoices: return tr ("Chord voices");
            case gen::timeMs: return tr ("Time (ms)");
            case gen::division: return tr ("Sync division");
            default: return tr (p.name);
        }
    }
    static juce::String parameterText (gen::Parameter p, float v)
    {
        return tr (gen::format (p, v).c_str());
    }
    float current (gen::Parameter p) const
    {
        return gen::value (state, p.id).value_or (0.0f);
    }
    void change (gen::Parameter p, float value)
    {
        auto next = state;
        if (! valid || ! gen::set (next, p.id, value) || next.fl == state.fl) return;
        refresh (next.fl);
        if (edit)
            edit ([kind = state.kind, id = p.id, value] (std::vector<std::uint8_t>& fl) {
                vfx::State st { kind, 0, fl, 0 };
                if (gen::set (st, id, value)) fl = std::move (st.fl);
            });
    }
    vfx::State state;
    bool valid = true;
    std::vector<Cell> cells;
};

// V9's fixed row matrix: all pins remain stable when routes are disabled or edited.
class MatrixBody final : public Body, private juce::Timer
{
    class Meter final : public juce::Component
    {
    public:
        void set (const std::array<float,4>& in, float out)
        {
            if (source == in && destination == out) return;
            source = in; destination = out; repaint();
        }
        void paint (juce::Graphics& g) override
        {
            auto a = getLocalBounds().reduced (3, 5);
            auto text = a.removeFromRight (40);
            const int h = std::max (1, a.getHeight() / 5);
            for (float v : source)
                drawBar (g, a.removeFromTop (h).reduced (0, 1), v, theme::colour::textSecondary);
            drawBar (g, a.reduced (0, 1), destination, theme::colour::accent);
            g.setColour (theme::colour::textPrimary);
            g.setFont (theme::font (theme::type::small));
            g.drawText (vfx::matrixOutputValid (destination) ? juce::String (juce::roundToInt (destination * 100.0f)) + "%" : juce::String ("—"),
                        text, juce::Justification::centredRight);
        }
    private:
        static void drawBar (juce::Graphics& g, juce::Rectangle<int> r, float value, juce::Colour colour)
        {
            g.setColour (theme::colour::bg4);
            g.fillRoundedRectangle (r.toFloat(), 2.0f);
            if (vfx::matrixOutputValid (value))
            {
                r.setWidth (juce::roundToInt (r.getWidth() * value));
                g.setColour (colour);
                g.fillRoundedRectangle (r.toFloat(), 2.0f);
            }
        }
        std::array<float,4> source { -1,-1,-1,-1 };
        float destination = -1.0f;
    };
    class CurveEditor final : public juce::Component
    {
    public:
        std::function<void (std::array<int, 5>)> onCommit;
        std::function<void (int)> onPoint;
        void selectPoint (int p) { selected = std::clamp (p, 0, 4); repaint(); }
        void set (const std::array<int, 5>& next, float input)
        {
            if (drag >= 0 && next != original) drag = -1; // preset/route changed
            if (drag < 0 && points != next) { points = next; repaint(); }
            if (live != input) { live = input; repaint(); }
        }
        void cancel() { drag = -1; repaint(); }
        void paint (juce::Graphics& g) override
        {
            auto r = plot();
            g.setColour (theme::colour::bg4); g.fillRoundedRectangle (r, 3.0f);
            g.setColour (theme::colour::textSecondary.withAlpha (0.25f));
            for (int k = 0; k < 5; ++k)
            {
                const float x = r.getX() + r.getWidth() * k / 4.0f, y = r.getY() + r.getHeight() * k / 4.0f;
                g.drawVerticalLine ((int) x, r.getY(), r.getBottom());
                g.drawHorizontalLine ((int) y, r.getX(), r.getRight());
            }
            juce::Path p; p.startNewSubPath (point (0));
            for (int k = 1; k < 5; ++k) p.lineTo (point (k));
            g.setColour (theme::colour::accent); g.strokePath (p, juce::PathStrokeType (2.0f));
            for (int k = 0; k < 5; ++k)
            {
                g.setColour (theme::colour::bg4); g.fillEllipse (juce::Rectangle<float> (11, 11).withCentre (point (k)));
                g.setColour (k == selected ? theme::colour::textPrimary : theme::colour::accent); g.drawEllipse (juce::Rectangle<float> (11, 11).withCentre (point (k)), 1.8f);
            }
            if (vfx::matrixOutputValid (live))
            {
                const float shaped = vfx::matrixShape (points, live);
                const juce::Point<float> dot (r.getX() + live * r.getWidth(), r.getBottom() - shaped * r.getHeight());
                g.setColour (theme::colour::textPrimary); g.fillEllipse (juce::Rectangle<float> (6, 6).withCentre (dot));
            }
            g.setColour (theme::colour::textSecondary); g.setFont (theme::font (theme::type::small));
            for (int k = 0; k < 5; ++k)
                g.drawText (juce::String (k * 25) + "%", juce::Rectangle<int> ((int) (r.getX() + r.getWidth() * k / 4) - 24, (int) r.getBottom() + 4, 48, 16), juce::Justification::centred);
            g.drawText ("100", juce::Rectangle<int> (0, (int) r.getY() - 6, 25, 16), juce::Justification::centred);
            g.drawText ("0", juce::Rectangle<int> (0, (int) r.getBottom() - 8, 25, 16), juce::Justification::centred);
            if (drag >= 0) g.drawText (juce::String (points[(std::size_t) drag]) + "%", getLocalBounds().removeFromTop (16), juce::Justification::centredRight);
        }
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! isEnabled() || ! plot().expanded (8).contains (e.position)) return;
            const auto r = plot(); if (r.getWidth() < 1.f || r.getHeight() < 1.f) return;
            drag = std::clamp ((int) std::lround (4 * (e.position.x - r.getX()) / r.getWidth()), 0, 4);
            selected = drag; if (onPoint) onPoint (selected);
            original = points; mouseDrag (e);
        }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (drag < 0 || ! isEnabled()) return;
            const auto r = plot();
            points[(std::size_t) drag] = std::clamp ((int) std::lround (100 * (r.getBottom() - e.position.y) / r.getHeight()), 0, 100);
            repaint();
        }
        void mouseUp (const juce::MouseEvent&) override
        {
            if (drag < 0) return;
            drag = -1;
            if (isEnabled() && points != original && onCommit) onCommit (points);
            repaint();
        }
    private:
        juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().withTrimmedLeft (28).withTrimmedRight (26).withTrimmedTop (18).withTrimmedBottom (24); }
        juce::Point<float> point (int k) const
        {
            const auto r = plot();
            return { r.getX() + r.getWidth() * k / 4, r.getBottom() - r.getHeight() * points[(std::size_t) k] / 100 };
        }
        std::array<int, 5> points { 0, 25, 50, 75, 100 }, original = points;
        float live = -1;
        int drag = -1, selected = 0;
    };
    class RouteDiagram final : public juce::Component
    {
    public:
        std::function<void (int)> onSource;
        void set (const vfx::MatrixRoute& next, int lane, int slot, const std::array<float, 4>& values, float dst)
        {
            if (route == next && row == lane && selected == slot && input == values && output == dst) return;
            route = next; row = lane; selected = slot; input = values; output = dst; repaint();
        }
        void paint (juce::Graphics& g) override
        {
            auto whole = getLocalBounds().reduced (3);
            auto sources = whole.removeFromLeft (168);
            auto dest = whole.removeFromRight (126).withSizeKeepingCentre (126, 62);
            const auto hub = whole.getCentre();
            const auto mode = route.combine == vfx::MatrixCombine::average ? tr ("Average") : route.combine == vfx::MatrixCombine::strongest ? tr ("Strongest") : tr ("Sum");
            const int height = sources.getHeight() / 4;
            for (int i = 0; i < vfx::matrixSourceCount; ++i)
            {
                const auto source = vfx::matrixSource (route, i);
                auto box = sources.removeFromTop (height).reduced (1, 2);
                auto colour = source.enabled ? theme::colour::accent : theme::colour::textDisabled;
                g.setColour (colour.withAlpha (source.enabled ? 0.8f : 0.25f));
                juce::Path wire; wire.startNewSubPath ((float) box.getRight(), (float) box.getCentreY());
                wire.lineTo ((float) hub.x - 26, (float) hub.y); g.strokePath (wire, juce::PathStrokeType (1.3f));
                g.setColour (theme::colour::bg4); g.fillRoundedRectangle (box.toFloat(), 3.f);
                if (vfx::matrixOutputValid (input[(std::size_t) i]) && source.enabled)
                {
                    g.setColour (colour.withAlpha (.20f));
                    g.fillRoundedRectangle (box.toFloat().withWidth (box.getWidth() * input[(std::size_t) i]), 3.f);
                }
                if (i == selected) { g.setColour (theme::colour::accent); g.drawRoundedRectangle (box.toFloat(), 3.f, 1.3f); }
                g.setColour (source.enabled ? theme::colour::textPrimary : theme::colour::textSecondary);
                g.setFont (theme::font (theme::type::small));
                const auto label = juce::String::charToString ((juce::juce_wchar) ('A' + i)) + "  CC " + juce::String (source.cc)
                    + (source.enabled ? "  " + (source.channel == 0 ? tr ("Any") : tr ("Ch") + " " + juce::String (source.channel)) : "  " + tr ("Off"));
                g.drawText (label, box.reduced (6, 0), juce::Justification::centredLeft);
            }
            g.setColour (theme::colour::accent); g.drawLine ((float) hub.x + 26, (float) hub.y, (float) dest.getX(), (float) dest.getCentreY(), 1.5f);
            auto centre = juce::Rectangle<int> (hub.x - 44, hub.y - 14, 88, 28);
            g.setColour (theme::colour::bg4); g.fillRoundedRectangle (centre.toFloat(), 4.f);
            g.setColour (theme::colour::textPrimary); g.drawText (mode, centre, juce::Justification::centred);
            g.setColour (theme::colour::bg4); g.fillRoundedRectangle (dest.toFloat(), 4.f);
            g.setColour (theme::colour::accent); g.drawRoundedRectangle (dest.toFloat(), 4.f, 1.2f);
            g.setColour (theme::colour::textPrimary);
            auto content = dest.reduced (6, 3);
            g.drawText (tr ("Mod {0}", { juce::String (row + 1) }), content.removeFromTop (18), juce::Justification::centred);
            g.drawText (vfx::matrixOutputValid (output) ? juce::String (juce::roundToInt (output * 100)) + "%" : juce::String ("—"),
                        content.removeFromTop (18), juce::Justification::centred);
            g.setColour (theme::colour::textSecondary);
            g.drawText (route.sendCc ? "CC " + juce::String (route.outputCc) + " / " + tr ("Ch") + " " + juce::String (route.outputChannel) : tr ("Direct control"),
                        content, juce::Justification::centred);
        }
        void mouseUp (const juce::MouseEvent& e) override
        {
            auto r = getLocalBounds().reduced (3).removeFromLeft (168);
            if (isEnabled() && r.contains (e.getPosition()) && onSource && r.getHeight() >= 4)
                onSource (std::clamp ((e.y - r.getY()) / (r.getHeight() / 4), 0, 3));
        }
    private:
        vfx::MatrixRoute route;
        int row = 0, selected = 0;
        std::array<float,4> input { -1,-1,-1,-1 };
        float output = -1;
    };
    struct Row
    {
        juce::TextButton enabled, sendCc;
        juce::Slider sourceCc, base, depth, slew, outputCc;
        juce::ComboBox sourceChannel, polarity, outputChannel;
        Meter meter;
    };
public:
    MatrixBody()
    {
        enabled.setClickingTogglesState (true);
        enabled.onClick = [this] { change ([on = enabled.getToggleState()] (auto& s) { s.enabled = on; }); };
        pass.setClickingTogglesState (true);
        pass.setButtonText (tr ("Pass matched CC"));
        pass.onClick = [this] { change ([on = pass.getToggleState()] (auto& s) { s.passSource = on; }); };
        addAndMakeVisible (enabled); addAndMakeVisible (pass);
        for (int i = 0; i < vfx::matrixRouteCount; ++i)
        {
            auto& r = rows[(std::size_t) i];
            r.enabled.setButtonText (tr ("Mod {0}", { juce::String (i + 1) }));
            r.enabled.setClickingTogglesState (true);
            r.enabled.onClick = [this, i] { rowEdit (i, &vfx::MatrixRoute::enabled, rows[(std::size_t) i].enabled.getToggleState()); };
            r.sendCc.setButtonText (tr ("Send"));
            r.sendCc.setClickingTogglesState (true);
            r.sendCc.onClick = [this, i] { rowEdit (i, &vfx::MatrixRoute::sendCc, rows[(std::size_t) i].sendCc.getToggleState()); };
            auto slider = [&] (juce::Slider& widget, int vfx::MatrixRoute::* field, int lo, int hi, const char* suffix, const char* hint) {
                widget.setSliderStyle (juce::Slider::IncDecButtons);
                widget.setRange (lo, hi, 1);
                widget.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 44, 24);
                widget.setTextValueSuffix (suffix);
                ui::setHint (widget, tr (hint));
                auto* control = &widget;
                widget.onValueChange = [this, i, field, control] { rowEdit (i, field, (int) control->getValue()); };
            };
            slider (r.sourceCc, &vfx::MatrixRoute::sourceCc, 0, 119, "", "Source CC");
            slider (r.base, &vfx::MatrixRoute::base, 0, 100, "%", "Base value");
            slider (r.depth, &vfx::MatrixRoute::depth, -100, 100, "%", "Signed modulation depth");
            slider (r.slew, &vfx::MatrixRoute::slewMs, 0, 2000, "", "Slew time constant (ms)");
            slider (r.outputCc, &vfx::MatrixRoute::outputCc, 0, 119, "", "Destination CC");
            r.sourceChannel.addItem (tr ("Any"), 1);
            for (int ch = 1; ch <= 16; ++ch)
            {
                r.sourceChannel.addItem (juce::String (ch), ch + 1);
                r.outputChannel.addItem (juce::String (ch), ch);
            }
            r.sourceChannel.onChange = [this, i] { rowEdit (i, &vfx::MatrixRoute::sourceChannel, rows[(std::size_t) i].sourceChannel.getSelectedId() - 1); };
            r.outputChannel.onChange = [this, i] { rowEdit (i, &vfx::MatrixRoute::outputChannel, rows[(std::size_t) i].outputChannel.getSelectedId()); };
            r.polarity.addItem (tr ("Unipolar"), 1); r.polarity.addItem (tr ("Bipolar"), 2);
            r.polarity.onChange = [this, i] { rowEdit (i, &vfx::MatrixRoute::bipolar, rows[(std::size_t) i].polarity.getSelectedId() == 2); };
            for (auto* component : std::initializer_list<juce::Component*> { &r.enabled, &r.sourceCc, &r.sourceChannel, &r.polarity,
                     &r.base, &r.depth, &r.slew, &r.sendCc, &r.outputCc, &r.outputChannel, &r.meter })
                addAndMakeVisible (*component);
            ui::setHint (r.enabled, tr ("Enable this route and its matching Patcher control output"));
            ui::setHint (r.sendCc, tr ("Also send the row as MIDI CC on the MIDI output"));
            ui::setHint (r.meter, tr ("Four source levels and modulation output"));
        }
        for (int i = 0; i < vfx::matrixRouteCount; ++i)
            selected.addItem (tr ("Mod {0}", { juce::String (i + 1) }), i + 1);
        selected.setSelectedId (1, juce::dontSendNotification);
        for (int i = 0; i < vfx::matrixSourceCount; ++i)
            sourceSlot.addItem (juce::String::charToString ((juce::juce_wchar) ('A' + i)), i + 1);
        sourceSlot.setSelectedId (1, juce::dontSendNotification);
        sourceSlot.onChange = [this] { cancelLearn(); curveEditor.cancel(); refreshAdvanced(); };
        selected.onChange = [this] { cancelLearn(); curveEditor.cancel(); refreshAdvanced(); };
        sourceEnabled.setButtonText (tr ("Input on")); sourceEnabled.setClickingTogglesState (true);
        sourceEnabled.onClick = [this] { sourceEdit ([v = sourceEnabled.getToggleState()] (auto& a) { a.enabled = v; }); };
        sourceChannel.addItem (tr ("Any"), 1);
        for (int i = 1; i <= 16; ++i) sourceChannel.addItem (juce::String (i), i + 1);
        sourceChannel.onChange = [this] { sourceEdit ([v = sourceChannel.getSelectedId() - 1] (auto& a) { a.channel = v; }); };
        sourcePolarity.addItem (tr ("Unipolar"), 1); sourcePolarity.addItem (tr ("Bipolar"), 2);
        sourcePolarity.onChange = [this] { sourceEdit ([v = sourcePolarity.getSelectedId() == 2] (auto& a) { a.bipolar = v; }); };
        auto numeric = [this] (juce::Slider& slider, int minimum, int maximum, const char* suffix, const char* hint) {
            slider.setSliderStyle (juce::Slider::IncDecButtons); slider.setRange (minimum, maximum, 1);
            slider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 44, 24);
            slider.setTextValueSuffix (suffix); ui::setHint (slider, tr (hint)); addAndMakeVisible (slider);
        };
        numeric (sourceCc, 0, 119, "", "Input CC");
        numeric (sourceDepth, -100, 100, "%", "Signed input depth");
        sourceCc.onValueChange = [this] { sourceEdit ([v = (int) sourceCc.getValue()] (auto& a) { a.cc = v; }); };
        sourceDepth.onValueChange = [this] { sourceEdit ([v = (int) sourceDepth.getValue()] (auto& a) { a.depth = v; }, true); };
        combine.addItem (tr ("Sum"), 1); combine.addItem (tr ("Average"), 2); combine.addItem (tr ("Strongest"), 3);
        combine.onChange = [this] { rowEdit (selectedRow(), &vfx::MatrixRoute::combine, (vfx::MatrixCombine) (combine.getSelectedId() - 1)); };
        learn.setButtonText (tr ("MIDI Learn")); learn.onClick = [this] { armLearn(); };
        curveEditor.onCommit = [this] (auto values) { sourceEdit ([values] (auto& a) { a.curve = values; }); };
        for (int k = 0; k < 5; ++k) curvePoint.addItem (juce::String (k * 25) + "%", k + 1);
        curvePoint.setSelectedId (1, juce::dontSendNotification);
        curvePoint.onChange = [this] { updateCurvePoint(); };
        curveEditor.onPoint = [this] (int k) { curvePoint.setSelectedId (k + 1, juce::dontSendNotification); updateCurvePoint(); };
        numeric (curveValue, 0, 100, "%", "Selected curve point output");
        curveValue.onValueChange = [this] { sourceEdit ([k = curveIndex(), v = (int) curveValue.getValue()] (auto& a) { a.curve[(std::size_t) k] = v; }); };
        ui::setHint (curvePoint, tr ("Curve point input position"));
        linear.setButtonText (tr ("Linear")); linear.onClick = [this] { sourceEdit ([] (auto& a) { a.curve = { 0, 25, 50, 75, 100 }; }); };
        ui::setHint (curveEditor, tr ("Drag points vertically; release to apply. Use the point selector and value for exact percentages."));
        ui::setHint (diagram, tr ("Click an input to edit or learn it"));
        diagram.onSource = [this] (int i) { sourceSlot.setSelectedId (i + 1, juce::sendNotificationSync); };
        for (int k = 0; k < vfx::matrixSceneCount; ++k)
        {
            auto& pad = scenePads[(std::size_t) k];
            pad.setButtonText (tr ("Scene {0}", { juce::String (k + 1) }));
            pad.onClick = [this, k] {
                sceneSlot.setSelectedId (k + 1, juce::sendNotificationSync);
                // Editing selects a capture slot. In live mode, captured pads
                // launch through the audio processor without changing the saved preset.
                if (settings.performance.enabled && settings.enabled && ! settings.morphEnabled
                    && settings.scenes[(std::size_t) k].captured)
                {
                    const auto keep = running ? running() : nullptr;
                    auto* p = keep ? keep->noteProcessor() : nullptr;
                    if (! p || p->kind() != vfx::Kind::modulationMatrix || ! p->requestMatrixScene (k))
                        padStatus.setText (tr ("No running matrix"), juce::dontSendNotification);
                    else
                        padStatus.setText (tr ("Launch requested: scene {0}", { juce::String (k + 1) }), juce::dontSendNotification);
                }
            };
            ui::setHint (pad, tr ("Select a scene slot; in Performance mode, launch a captured scene at the chosen quantization"));
            addAndMakeVisible (pad);
        }
        padStatus.setJustificationType (juce::Justification::centredRight);
        padStatus.setFont (theme::font (theme::type::small));
        addAndMakeVisible (padStatus);
        sceneSlot.onChange = [this] { refreshAdvanced(); };
        capture.setButtonText (tr ("Capture")); recall.setButtonText (tr ("Recall")); clear.setButtonText (tr ("Clear"));
        capture.onClick = [this] { change ([i = sceneIndex()] (auto& s) { vfx::captureMatrixScene (s, i); }); };
        recall.onClick = [this] { change ([i = sceneIndex()] (auto& s) { vfx::recallMatrixScene (s, i); }); };
        clear.onClick = [this] { change ([i = sceneIndex()] (auto& s) { vfx::clearMatrixScene (s, i); }); };
        pairA.onChange = [this] { change ([i = pairA.getSelectedId() - 1] (auto& s) { vfx::setMatrixMorphPair (s, i, s.morphB); }); refreshAdvanced(); };
        pairB.onChange = [this] { change ([i = pairB.getSelectedId() - 1] (auto& s) { vfx::setMatrixMorphPair (s, s.morphA, i); }); refreshAdvanced(); };
        morphOn.setClickingTogglesState (true);
        morphOn.onClick = [this] { change ([on = morphOn.getToggleState()] (auto& s) { vfx::setMatrixMorphEnabled (s, on); }); };
        morphOn.setButtonText (tr ("Morph A/B"));
        morph.setSliderStyle (juce::Slider::LinearHorizontal); morph.setRange (0, 1000, 1);
        morph.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 24);
        morph.textFromValueFunction = [] (double v) { return juce::String (v / 10.0, 1) + "%"; };
        morph.valueFromTextFunction = [] (const juce::String& v) { return v.getDoubleValue() * 10.0; };
        morph.onValueChange = [this] { change ([v = (int) morph.getValue()] (auto& s) { s.morphPosition = v; }); };
        for (auto* component : std::initializer_list<juce::Component*> { &selected, &sourceSlot, &sourceEnabled, &sourceChannel, &sourcePolarity,
                 &combine, &learn, &curveEditor, &curvePoint, &linear, &diagram, &sceneSlot, &capture, &recall, &clear, &pairA, &pairB, &morphOn, &morph })
            addAndMakeVisible (*component);
        performanceOn.setButtonText (tr ("Performance")); performanceOn.setClickingTogglesState (true);
        performanceOn.onClick = [this] { change ([on = performanceOn.getToggleState()] (auto& s) {
            if (on) vfx::setMatrixMorphEnabled (s, false);
            s.performance.enabled = on;
        }); };
        triggerPass.setButtonText (tr ("Pass trigger")); triggerPass.setClickingTogglesState (true);
        triggerPass.onClick = [this] { change ([on = triggerPass.getToggleState()] (auto& s) { s.performance.passTrigger = on; }); };
        numeric (triggerCc, -1, 119, "", "Scene CC (-1 disables, values 0–7 recall scenes 1–8)");
        triggerCc.onValueChange = [this] { change ([v = (int) triggerCc.getValue()] (auto& s) { s.performance.sceneCc = v; }); };
        triggerChannel.addItem (tr ("Any"), 1);
        for (int i = 1; i <= 16; ++i) triggerChannel.addItem (juce::String (i), i + 1);
        triggerChannel.onChange = [this] { change ([v = triggerChannel.getSelectedId() - 1] (auto& s) { s.performance.channel = v; }); };
        numeric (quantize, 0, 15360, "", "Scene quantization (ticks, 960 = quarter note, 0 = immediate)");
        numeric (fade, 0, 15360, "", "Scene transition duration (ticks, 960 = quarter note, 0 = instant)");
        quantize.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 70, 24);
        fade.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 70, 24);
        quantize.onValueChange = [this] { change ([v = (int) quantize.getValue()] (auto& s) { s.performance.quantizeTicks = v; }); };
        fade.onValueChange = [this] { change ([v = (int) fade.getValue()] (auto& s) { s.performance.fadeTicks = v; }); };
        auto timingMenu = [this] (juce::ComboBox& box, bool isFade) {
            box.addItem (isFade ? tr ("Instant") : tr ("Immediate"), 1);
            const char* names[] = { "1/32", "1/16", "1/8", "1/4", "1/2", "1 whole note", "2 whole notes", "4 whole notes" };
            for (int k = 0; k < 8; ++k) box.addItem (tr (names[k]), k + 2);
            box.addItem (tr ("Custom ticks"), 10);
            auto* control = &box;
            box.onChange = [this, control, isFade] {
                const int id = control->getSelectedId();
                if (id >= 1 && id <= 9)
                {
                    const int ticks = id == 1 ? 0 : 120 * (1 << (id - 2));
                    change ([ticks, isFade] (auto& s) {
                        if (isFade) s.performance.fadeTicks = ticks;
                        else s.performance.quantizeTicks = ticks;
                    });
                }
                refreshTimingMenus();
            };
            addAndMakeVisible (box);
        };
        timingMenu (quantizeGrid, false); timingMenu (fadeGrid, true);
        for (int i = 0; i < vfx::matrixClipBindingCount; ++i)
            bindingSlot.addItem (tr ("Slot {0}", { juce::String (i + 1) }), i + 1);
        bindingSlot.setSelectedId (1, juce::dontSendNotification);
        bindingSlot.onChange = [this] { refreshPerformance(); };
        for (auto* box : { &clipScene, &cueScene })
        {
            box->addItem (tr ("Disabled"), 1);
            for (int i = 0; i < vfx::matrixSceneCount; ++i) box->addItem (tr ("Scene {0}", { juce::String (i + 1) }), i + 2);
        }
        clipUidEditor.setInputRestrictions (16, "0123456789abcdefABCDEF");
        clipUidEditor.setTextToShowWhenEmpty (tr ("16-digit clip UID"), theme::colour::textSecondary);
        ui::setHint (clipUidEditor, tr ("Stable hexadecimal Playlist clip identity; play a clip and choose Use last clip"));
        useClip.setButtonText (tr ("Use last clip"));
        useClip.onClick = [this] {
            auto device = running ? running() : nullptr;
            auto* p = device ? device->noteProcessor() : nullptr;
            if (p && p->kind() == vfx::Kind::modulationMatrix && p->matrixClipUid() != 0)
                clipUidEditor.setText (juce::String (uids::toHex (p->matrixClipUid())), false);
        };
        applyClip.setButtonText (tr ("Apply clip"));
        applyClip.onClick = [this] {
            const int i = bindingIndex(), scene = clipScene.getSelectedId() - 2;
            const auto uid = uids::fromHex (clipUidEditor.getText().toStdString());
            if (scene >= 0 && uid == 0) { performanceStatus.setText (tr ("A valid clip UID is required"), juce::dontSendNotification); return; }
            change ([i, scene, uid] (auto& s) { s.performance.clips[(std::size_t) i] = scene < 0 ? vfx::MatrixClipBinding {} : vfx::MatrixClipBinding { uid, scene }; });
            refreshPerformance();
        };
        numeric (cueTick, 0, 2147483647, "", "Absolute song tick (960 per quarter note)");
        cueTick.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 100, 24);
        applyCue.setButtonText (tr ("Apply cue"));
        applyCue.onClick = [this] {
            const int i = bindingIndex(), scene = cueScene.getSelectedId() - 2, tick = (int) cueTick.getValue();
            change ([i, scene, tick] (auto& s) { s.performance.cues[(std::size_t) i] = scene < 0 ? vfx::MatrixTimelineCue {} : vfx::MatrixTimelineCue { tick, scene }; });
            refreshPerformance();
        };
        performanceStatus.setJustificationType (juce::Justification::centredRight);
        for (auto* c : std::initializer_list<juce::Component*> { &performanceOn, &triggerPass, &triggerChannel, &bindingSlot,
            &clipUidEditor, &clipScene, &useClip, &applyClip, &cueScene, &applyCue, &performanceStatus })
            addAndMakeVisible (*c);
        refresh (vfx::writeMatrix (vfx::defaultMatrix()));
        startTimerHz (30);
    }
    ~MatrixBody() override { stopTimer(); }
    int preferredWidth() const override { return 1080; }
    int preferredHeight() const override { return 930; }

    void refresh (const std::vector<std::uint8_t>& fl) override
    {
        const auto parsed = vfx::parseMatrix (fl);
        if (! parsed || *parsed != settings) { if (learning) cancelLearn(); curveEditor.cancel(); }
        valid = parsed.has_value(); settings = parsed.value_or (vfx::MatrixSettings {});
        enabled.setButtonText (settings.enabled ? tr ("Enabled") : tr ("Bypassed"));
        enabled.setToggleState (settings.enabled, juce::dontSendNotification);
        pass.setToggleState (settings.passSource, juce::dontSendNotification);
        enabled.setEnabled (valid); pass.setEnabled (valid);
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            auto& r = rows[i];
            const auto& s = settings.routes[i];
            r.enabled.setToggleState (s.enabled, juce::dontSendNotification);
            r.sendCc.setToggleState (s.sendCc, juce::dontSendNotification);
            r.sourceCc.setValue (s.sourceCc, juce::dontSendNotification);
            r.sourceChannel.setSelectedId (s.sourceChannel + 1, juce::dontSendNotification);
            r.polarity.setSelectedId (s.bipolar ? 2 : 1, juce::dontSendNotification);
            const auto levels = vfx::matrixLevels (settings, (int) i);
            r.base.setValue (levels.base, juce::dontSendNotification);
            r.depth.setValue (levels.depth, juce::dontSendNotification);
            r.slew.setValue (s.slewMs, juce::dontSendNotification);
            r.outputCc.setValue (s.outputCc, juce::dontSendNotification);
            r.outputChannel.setSelectedId (s.outputChannel, juce::dontSendNotification);
            for (auto* component : std::initializer_list<juce::Component*> { &r.enabled, &r.sourceCc, &r.sourceChannel, &r.polarity,
                     &r.base, &r.depth, &r.slew, &r.sendCc })
                component->setEnabled (valid);
            r.base.setEnabled (valid && ! settings.morphEnabled); r.depth.setEnabled (valid && s.primaryEnabled && ! settings.morphEnabled);
            r.sourceCc.setEnabled (valid && s.primaryEnabled); r.sourceChannel.setEnabled (valid && s.primaryEnabled); r.polarity.setEnabled (valid && s.primaryEnabled);
            r.outputCc.setEnabled (valid && s.sendCc); r.outputChannel.setEnabled (valid && s.sendCc);
            if (! valid || ! settings.enabled || ! s.enabled) r.meter.set ({ -1,-1,-1,-1 }, -1.0f);
        }
        refreshAdvanced();
        refreshPerformance();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().reduced (12, 8);
        area.removeFromTop (36);
        g.setColour (theme::colour::textSecondary);
        g.setFont (theme::font (theme::type::small));
        g.drawText (valid ? tr ("Map Mod 1–8 in Patcher or Rack; enable Send for MIDI CC. Standalone matrices also appear under internal controllers.")
                          : tr ("Invalid matrix state. Load a preset to restore valid settings."),
                    area.removeFromTop (24), juce::Justification::centredLeft);
        auto sceneHeader = area.removeFromTop (22);
        g.drawText (tr ("Scene pads"), sceneHeader.removeFromLeft (240), juce::Justification::centredLeft);
        area.removeFromTop (44);
        auto header = area.removeFromTop (24);
        const char* labels[] = { "Route", "Input CC", "Input ch.", "Polarity", "Base", "Depth", "Slew (ms)", "MIDI CC",
                                 "Output CC", "Output ch.", "Live A–D / out" };
        const auto columns = cells (header);
        for (std::size_t i = 0; i < columns.size(); ++i)
            g.drawText (tr (labels[i]), columns[i].reduced (2, 0), juce::Justification::centred);
        for (int i = 0; i < vfx::matrixRouteCount; ++i)
        {
            auto row = area.removeFromTop (38);
            if (i % 2 == 0)
            {
                g.setColour (theme::colour::bg4.withAlpha (0.32f));
                g.fillRoundedRectangle (row.toFloat().reduced (0, 1), 3.0f);
            }
        }
        area.removeFromTop (4);
        g.setColour (theme::colour::textSecondary);
        auto h = area.removeFromTop (22);
        g.drawText (tr ("Source routing / MIDI learn"), h.removeFromLeft (250), juce::Justification::centredLeft);
        g.drawText (learnStatus, h, juce::Justification::centredRight);
        auto header2 = area.removeFromTop (18);
        for (const auto& pair : std::initializer_list<std::pair<const char*, int>> {
            { "Route", 84 }, { "Source", 76 }, { "Enable", 102 }, { "CC", 90 }, { "Channel", 88 },
            { "Polarity", 100 }, { "Depth", 96 }, { "Combine", 120 } })
            g.drawText (tr (pair.first), header2.removeFromLeft (pair.second).reduced (2, 0), juce::Justification::centredLeft);
        area.removeFromTop (30);
        auto plots = area.removeFromTop (26);
        auto curveHeading = plots.removeFromLeft (480);
        g.drawText (tr ("Response curve"), curveHeading.removeFromLeft (175), juce::Justification::centredLeft);
        g.drawText (tr ("Select a source in the routing diagram"), plots, juce::Justification::centredLeft);
        area.removeFromTop (110);
        g.drawText (tr ("Scene bank / A–B morph — capture or recall all levels"), area.removeFromTop (22), juce::Justification::centredLeft);
        area.removeFromTop (30 + 6);
        g.drawText (tr ("Performance scenes — CC values 0–7 · 960 ticks = quarter note"), area.removeFromTop (22), juce::Justification::centredLeft);
        auto h2 = area.removeFromTop (18);
        for (const auto& pair : std::initializer_list<std::pair<const char*, int>> {
            { "Mode", 116 }, { "Scene CC", 96 }, { "Channel", 92 }, { "Forward", 116 },
            { "Quantize ticks", 146 }, { "Fade ticks", 146 } })
            g.drawText (tr (pair.first), h2.removeFromLeft (pair.second).reduced (2, 0), juce::Justification::centredLeft);
        area.removeFromTop (30);
        auto musical = area.removeFromTop (30);
        musical.removeFromLeft (420);
        g.drawText (tr ("Musical timing"), musical.removeFromLeft (146), juce::Justification::centredLeft);
        auto h3 = area.removeFromTop (18);
        for (const auto& pair : std::initializer_list<std::pair<const char*, int>> {
            { "Binding slot", 96 }, { "Clip UID (hex)", 172 }, { "Clip scene", 112 }, { "", 232 },
            { "Timeline tick", 150 }, { "Cue scene", 112 } })
            if (*pair.first) g.drawText (tr (pair.first), h3.removeFromLeft (pair.second).reduced (2, 0), juce::Justification::centredLeft);
            else h3.removeFromLeft (pair.second);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12, 8);
        auto top = area.removeFromTop (36).reduced (2, 3);
        enabled.setBounds (top.removeFromLeft (108)); top.removeFromLeft (8);
        pass.setBounds (top.removeFromLeft (150));
        area.removeFromTop (24);
        auto sceneHeader = area.removeFromTop (22);
        sceneHeader.removeFromLeft (240); padStatus.setBounds (sceneHeader.reduced (3, 0));
        auto pads = area.removeFromTop (44);
        const int padWidth = pads.getWidth() / vfx::matrixSceneCount;
        for (auto& pad : scenePads) pad.setBounds (pads.removeFromLeft (padWidth).reduced (3, 3));
        area.removeFromTop (24);
        for (auto& r : rows)
        {
            const auto c = cells (area.removeFromTop (38));
            std::array<juce::Component*, 11> widgets { &r.enabled, &r.sourceCc, &r.sourceChannel, &r.polarity, &r.base,
                &r.depth, &r.slew, &r.sendCc, &r.outputCc, &r.outputChannel, &r.meter };
            for (std::size_t i = 0; i < widgets.size(); ++i)
                widgets[i]->setBounds (c[i].reduced (3, 4));
        }
        area.removeFromTop (4 + 22 + 18);
        auto row = area.removeFromTop (30);
        selected.setBounds (row.removeFromLeft (84).reduced (2, 2));
        sourceSlot.setBounds (row.removeFromLeft (76).reduced (2, 2));
        sourceEnabled.setBounds (row.removeFromLeft (102).reduced (2, 2));
        sourceCc.setBounds (row.removeFromLeft (90).reduced (2, 2));
        sourceChannel.setBounds (row.removeFromLeft (88).reduced (2, 2));
        sourcePolarity.setBounds (row.removeFromLeft (100).reduced (2, 2));
        sourceDepth.setBounds (row.removeFromLeft (96).reduced (2, 2));
        combine.setBounds (row.removeFromLeft (120).reduced (2, 2));
        learn.setBounds (row.removeFromLeft (126).reduced (2, 2));
        auto headings = area.removeFromTop (26).removeFromLeft (466);
        linear.setBounds (headings.removeFromRight (86).reduced (2, 1));
        curveValue.setBounds (headings.removeFromRight (94).reduced (2, 1));
        curvePoint.setBounds (headings.removeFromRight (78).reduced (2, 1));
        row = area.removeFromTop (110);
        curveEditor.setBounds (row.removeFromLeft (468).reduced (2, 0));
        diagram.setBounds (row.reduced (6, 0));
        area.removeFromTop (22);
        row = area.removeFromTop (30);
        sceneSlot.setBounds (row.removeFromLeft (130).reduced (2, 2));
        capture.setBounds (row.removeFromLeft (100).reduced (2, 2));
        recall.setBounds (row.removeFromLeft (100).reduced (2, 2));
        clear.setBounds (row.removeFromLeft (84).reduced (2, 2));
        pairA.setBounds (row.removeFromLeft (130).reduced (2, 2));
        pairB.setBounds (row.removeFromLeft (130).reduced (2, 2));
        morphOn.setBounds (row.removeFromLeft (110).reduced (2, 2));
        morph.setBounds (row.reduced (4, 2));
        area.removeFromTop (6 + 22 + 18);
        row = area.removeFromTop (30);
        performanceOn.setBounds (row.removeFromLeft (116).reduced (2, 2));
        triggerCc.setBounds (row.removeFromLeft (96).reduced (2, 2));
        triggerChannel.setBounds (row.removeFromLeft (92).reduced (2, 2));
        triggerPass.setBounds (row.removeFromLeft (116).reduced (2, 2));
        quantize.setBounds (row.removeFromLeft (146).reduced (2, 2));
        fade.setBounds (row.removeFromLeft (146).reduced (2, 2));
        performanceStatus.setBounds (row.reduced (4, 2));
        auto musical = area.removeFromTop (30);
        musical.removeFromLeft (566);
        quantizeGrid.setBounds (musical.removeFromLeft (146).reduced (2, 2));
        fadeGrid.setBounds (musical.removeFromLeft (146).reduced (2, 2));
        area.removeFromTop (18);
        row = area.removeFromTop (30);
        bindingSlot.setBounds (row.removeFromLeft (96).reduced (2, 2));
        clipUidEditor.setBounds (row.removeFromLeft (172).reduced (2, 2));
        clipScene.setBounds (row.removeFromLeft (112).reduced (2, 2));
        useClip.setBounds (row.removeFromLeft (122).reduced (2, 2));
        applyClip.setBounds (row.removeFromLeft (110).reduced (2, 2));
        cueTick.setBounds (row.removeFromLeft (150).reduced (2, 2));
        cueScene.setBounds (row.removeFromLeft (112).reduced (2, 2));
        applyCue.setBounds (row.removeFromLeft (110).reduced (2, 2));
    }

private:
    void refreshTimingMenus()
    {
        const auto idForTicks = [] (int ticks) {
            if (ticks == 0) return 1;
            for (int k = 0; k < 8; ++k) if (ticks == 120 * (1 << k)) return k + 2;
            return 10;
        };
        quantizeGrid.setSelectedId (idForTicks (settings.performance.quantizeTicks), juce::dontSendNotification);
        fadeGrid.setSelectedId (idForTicks (settings.performance.fadeTicks), juce::dontSendNotification);
        quantizeGrid.setEnabled (valid); fadeGrid.setEnabled (valid);
    }
    void updatePads (int active, int queued)
    {
        for (int k = 0; k < vfx::matrixSceneCount; ++k)
        {
            auto& pad = scenePads[(std::size_t) k];
            const bool captured = settings.scenes[(std::size_t) k].captured;
            const auto state = k == queued ? tr ("Queued") : k == active ? tr ("Active") : captured ? tr ("Saved") : tr ("Empty");
            const auto title = tr ("Scene {0}", { juce::String (k + 1) }) + " · " + state;
            if (pad.getButtonText() != title) pad.setButtonText (title);
            pad.setToggleState (k == sceneIndex(), juce::dontSendNotification);
            pad.setEnabled (valid);
        }
    }
    int bindingIndex() const { return std::clamp (bindingSlot.getSelectedId() - 1, 0, vfx::matrixClipBindingCount - 1); }
    void refreshPerformance()
    {
        const auto& p = settings.performance;
        performanceOn.setToggleState (p.enabled, juce::dontSendNotification);
        triggerPass.setToggleState (p.passTrigger, juce::dontSendNotification);
        triggerCc.setValue (p.sceneCc, juce::dontSendNotification);
        triggerChannel.setSelectedId (p.channel + 1, juce::dontSendNotification);
        quantize.setValue (p.quantizeTicks, juce::dontSendNotification);
        fade.setValue (p.fadeTicks, juce::dontSendNotification);
        refreshTimingMenus();
        const auto i = (std::size_t) bindingIndex();
        const auto& clip = p.clips[i]; const auto& cue = p.cues[i];
        clipUidEditor.setText (clip.uid ? juce::String (uids::toHex (clip.uid)) : juce::String(), false);
        clipScene.setSelectedId (clip.scene + 2, juce::dontSendNotification);
        cueTick.setValue (cue.tick, juce::dontSendNotification);
        cueScene.setSelectedId (cue.scene + 2, juce::dontSendNotification);
        for (auto* c : std::initializer_list<juce::Component*> { &performanceOn, &triggerPass, &triggerCc, &triggerChannel, &quantize, &fade,
            &bindingSlot, &clipUidEditor, &clipScene, &useClip, &applyClip, &cueTick, &cueScene, &applyCue })
            c->setEnabled (valid);
    }
    int selectedRow() const { return std::clamp (selected.getSelectedId() - 1, 0, vfx::matrixRouteCount - 1); }
    int selectedSource() const { return std::clamp (sourceSlot.getSelectedId() - 1, 0, vfx::matrixSourceCount - 1); }
    int curveIndex() const { return std::clamp (curvePoint.getSelectedId() - 1, 0, 4); }
    void updateCurvePoint()
    {
        const auto a = vfx::matrixSource (settings.routes[(std::size_t) selectedRow()], selectedSource());
        const int k = curveIndex(); curveEditor.selectPoint (k);
        curveValue.setValue (a.curve[(std::size_t) k], juce::dontSendNotification);
    }
    int sceneIndex() const { return std::clamp (sceneSlot.getSelectedId() - 1, 0, vfx::matrixSceneCount - 1); }
    void sourceEdit (std::function<void (vfx::MatrixSource&)> fn, bool depthEdit = false)
    {
        const int row = selectedRow(), slot = selectedSource();
        change ([row, slot, fn = std::move (fn), depthEdit] (auto& s) {
            if (depthEdit && s.morphEnabled) return;
            auto& r = s.routes[(std::size_t) row];
            auto a = vfx::matrixSource (r, slot); fn (a); vfx::setMatrixSource (r, slot, a);
        });
    }
    void refreshAdvanced()
    {
        const auto i = selectedRow(), slot = selectedSource();
        const auto& r = settings.routes[(std::size_t) i];
        const auto a = vfx::matrixSource (r, slot);
        sourceEnabled.setToggleState (a.enabled, juce::dontSendNotification);
        sourceCc.setValue (a.cc, juce::dontSendNotification);
        sourceChannel.setSelectedId (a.channel + 1, juce::dontSendNotification);
        sourcePolarity.setSelectedId (a.bipolar ? 2 : 1, juce::dontSendNotification);
        sourceDepth.setValue (vfx::matrixDepth (vfx::matrixLevels (settings, i), slot), juce::dontSendNotification);
        combine.setSelectedId ((int) r.combine + 1, juce::dontSendNotification);
        for (auto* c : std::initializer_list<juce::Component*> { &selected, &sourceSlot, &sourceEnabled, &combine, &learn, &diagram })
            c->setEnabled (valid);
        for (auto* c : std::initializer_list<juce::Component*> { &sourceCc, &sourceChannel, &sourcePolarity, &curveEditor, &curvePoint, &curveValue, &linear })
            c->setEnabled (valid && a.enabled);
        sourceDepth.setEnabled (valid && a.enabled && ! settings.morphEnabled);
        curveEditor.set (a.curve, -1.0f); updateCurvePoint();
        diagram.set (r, i, slot, { -1,-1,-1,-1 }, -1.0f);
        const int current = sceneIndex();
        // Update captured labels without notifying callbacks. Empty scenes remain
        // selectable as capture slots; morph endpoint readiness is checked separately.
        unsigned capturedMask = 0;
        for (int k = 0; k < vfx::matrixSceneCount; ++k)
            if (settings.scenes[(std::size_t) k].captured) capturedMask |= 1u << k;
        if (sceneSlot.getNumItems() == 0 || capturedMask != sceneMask)
        {
            sceneMask = capturedMask;
            sceneSlot.clear (juce::dontSendNotification); pairA.clear (juce::dontSendNotification); pairB.clear (juce::dontSendNotification);
            for (int k = 0; k < vfx::matrixSceneCount; ++k)
            {
                const auto label = tr ("Scene {0}", { juce::String (k + 1) });
                const auto mark = settings.scenes[(std::size_t) k].captured ? juce::String (" ✓") : juce::String();
                sceneSlot.addItem (label + mark, k + 1);
                pairA.addItem ("A: " + label + mark, k + 1);
                pairB.addItem ("B: " + label + mark, k + 1);
            }
        }
        sceneSlot.setSelectedId (current + 1, juce::dontSendNotification);
        pairA.setSelectedId (settings.morphA + 1, juce::dontSendNotification);
        pairB.setSelectedId (settings.morphB + 1, juce::dontSendNotification);
        const bool editable = valid && ! settings.morphEnabled;
        const bool captured = settings.scenes[(std::size_t) current].captured;
        capture.setEnabled (editable); recall.setEnabled (editable && captured); clear.setEnabled (editable && captured);
        sceneSlot.setEnabled (valid); pairA.setEnabled (editable); pairB.setEnabled (editable);
        morphOn.setEnabled (valid && vfx::matrixMorphReady (settings));
        morphOn.setToggleState (settings.morphEnabled, juce::dontSendNotification);
        morph.setEnabled (valid && settings.morphEnabled); morph.setValue (settings.morphPosition, juce::dontSendNotification);
        updatePads (-1, -1);
    }
    void cancelLearn()
    {
        learning = false; learnDevice.reset(); learnProcessor = nullptr;
        learn.setButtonText (tr ("MIDI Learn"));
        learnStatus = juce::String(); repaint();
    }
    void armLearn()
    {
        const int slot = selectedSource();
        const bool cancel = learning && learnSlot == slot;
        cancelLearn();
        if (cancel || ! valid) return;
        auto keep = running ? running() : nullptr;
        auto* p = keep ? keep->noteProcessor() : nullptr;
        if (! p || p->kind() != vfx::Kind::modulationMatrix)
        { learnStatus = tr ("No running matrix"); repaint(); return; }
        learnDevice = keep; learnProcessor = p; learnBaseline = p->matrixLearnEvent();
        learnIndex = selectedRow(); learnSlot = slot; learning = true;
        learn.setButtonText (tr ("Cancel learn"));
        learnStatus = tr ("Move one MIDI CC routed to this matrix"); repaint();
    }
    static std::array<juce::Rectangle<int>, 11> cells (juce::Rectangle<int> r)
    {
        // Proportional columns leave room for the four source and output meters.
        constexpr int widths[] = { 82, 88, 82, 94, 90, 92, 94, 72, 90, 80, 192 };
        constexpr int sum = 1056;
        const int w = r.getWidth();
        std::array<juce::Rectangle<int>, 11> c {};
        for (std::size_t i = 0; i + 1 < c.size(); ++i)
            c[i] = r.removeFromLeft (w * widths[i] / sum);
        c.back() = r;
        return c;
    }
    template <class T>
    void rowEdit (int index, T vfx::MatrixRoute::* field, T value)
    {
        change ([index, field, value] (auto& s) {
            if constexpr (std::is_same_v<T, int>)
                if (s.morphEnabled && (field == &vfx::MatrixRoute::base || field == &vfx::MatrixRoute::depth)) return;
            s.routes[(std::size_t) index].*field = value;
        });
    }
    void change (std::function<void (vfx::MatrixSettings&)> fn)
    {
        if (! valid) return;
        cancelLearn();
        auto next = settings; fn (next);
        if (next == settings) return;
        const auto bytes = vfx::writeMatrix (next);
        if (! vfx::parseMatrix (bytes)) { performanceStatus.setText (tr ("Invalid or duplicate binding"), juce::dontSendNotification); return; }
        refresh (bytes);
        if (edit) edit ([fn = std::move (fn)] (auto& fl) {
            if (auto s = vfx::parseMatrix (fl))
            {
                fn (*s);
                auto bytes = vfx::writeMatrix (*s);
                if (vfx::parseMatrix (bytes)) fl = std::move (bytes);
            }
        });
    }
    void timerCallback() override
    {
        const auto keep = running ? running() : nullptr;
        auto* p = keep ? keep->noteProcessor() : nullptr;
        if (learning)
        {
            if (! isShowing() || learnDevice.lock() != keep || ! p || p != learnProcessor) cancelLearn();
            else if (const auto event = p->matrixLearnEvent(); event != 0 && event != learnBaseline)
            {
                const int cc = (int) (event & 127), ch = (int) ((event >> 7) & 15) + 1;
                const int row = learnIndex, slot = learnSlot;
                cancelLearn();
                change ([row, slot, cc, ch] (auto& s) {
                    auto& r = s.routes[(std::size_t) row]; auto a = vfx::matrixSource (r, slot);
                    a.enabled = true; a.cc = cc; a.channel = ch; vfx::setMatrixSource (r, slot, a);
                });
                learnStatus = tr ("Learned CC {0}, channel {1}", { juce::String (cc), juce::String (ch) }); repaint();
            }
        }
        const bool active = valid && settings.enabled && settings.performance.enabled && p && p->kind() == vfx::Kind::modulationMatrix;
        if (active)
        {
            const int queued = p->matrixQueuedScene(), scene = p->matrixActiveScene();
            const auto status = queued >= 0 ? tr ("Queued scene {0}", { juce::String (queued + 1) })
                : scene >= 0 ? tr ("Target scene {0}", { juce::String (scene + 1) }) : tr ("Ready");
            updatePads (scene, queued);
            const auto progress = p->matrixSceneProgress();
            const auto live = queued >= 0 ? status : scene >= 0 && progress >= 0.0f && progress < 1.0f
                ? tr ("Scene {0}", { juce::String (scene + 1) }) + " · " + juce::String (juce::roundToInt (progress * 100.0f)) + "%"
                : status;
            padStatus.setText (live, juce::dontSendNotification);
            // Keep the label useful without overwriting a just-rejected edit each timer tick.
            if (status != lastPerformanceStatus) { lastPerformanceStatus = status; performanceStatus.setText (status, juce::dontSendNotification); }
        }
        else
        {
            updatePads (-1, -1);
            padStatus.setText (settings.performance.enabled ? tr ("No running matrix") : tr ("Select a slot to capture or recall"), juce::dontSendNotification);
            if (lastPerformanceStatus.isNotEmpty())
            { lastPerformanceStatus = juce::String(); performanceStatus.setText (juce::String(), juce::dontSendNotification); }
        }
        useClip.setEnabled (valid && p && p->kind() == vfx::Kind::modulationMatrix && p->matrixClipUid() != 0);
        for (int i = 0; i < vfx::matrixRouteCount; ++i)
        {
            const bool show = valid && settings.enabled && settings.routes[(std::size_t) i].enabled
                           && p != nullptr && p->kind() == vfx::Kind::modulationMatrix;
            std::array<float,4> in { -1,-1,-1,-1 };
            if (show) for (int k = 0; k < vfx::matrixSourceCount; ++k) in[(std::size_t) k] = p->matrixSourceInput (i, k);
            const float out = show ? p->controlOutput (i) : -1.0f;
            rows[(std::size_t) i].meter.set (in, out);
            if (i == selectedRow())
            {
                const auto slot = selectedSource();
                const auto& r = settings.routes[(std::size_t) i];
                curveEditor.set (vfx::matrixSource (r, slot).curve, in[(std::size_t) slot]);
                diagram.set (r, i, slot, in, out);
            }
        }
    }
    juce::TextButton enabled, pass, sourceEnabled, learn, linear, capture, recall, clear, morphOn;
    juce::ComboBox selected, sourceSlot, sourceChannel, sourcePolarity, combine, sceneSlot, pairA, pairB, curvePoint;
    juce::Slider sourceCc, sourceDepth, morph, curveValue;
    juce::TextButton performanceOn, triggerPass, useClip, applyClip, applyCue;
    juce::Slider triggerCc, quantize, fade, cueTick;
    juce::ComboBox triggerChannel, bindingSlot, clipScene, cueScene, quantizeGrid, fadeGrid;
    std::array<juce::TextButton, vfx::matrixSceneCount> scenePads;
    juce::Label padStatus;
    juce::TextEditor clipUidEditor;
    juce::Label performanceStatus;
    juce::String lastPerformanceStatus;
    CurveEditor curveEditor;
    RouteDiagram diagram;
    std::weak_ptr<Instrument> learnDevice;
    vfx::Processor* learnProcessor = nullptr;
    std::uint64_t learnBaseline = 0;
    int learnIndex = 0, learnSlot = 0;
    unsigned sceneMask = 0;
    bool learning = false;
    juce::String learnStatus;
    std::array<Row, vfx::matrixRouteCount> rows;
    vfx::MatrixSettings settings;
    bool valid = true;
};

class PendingBody final : public Body
{
public:
    void refresh (const std::vector<std::uint8_t>&) override {}
    int preferredHeight() const override { return 80; }
    void paint (juce::Graphics& g) override
    {
        g.setColour (theme::colour::textSecondary);
        g.setFont (theme::font (theme::type::body));
        g.drawFittedText (tr ("LYNX SHARE keeps this plugin's settings (from FL Studio) and passes its notes through unchanged."),
                          getLocalBounds().reduced (14, 8), juce::Justification::topLeft, 3);
    }
};

std::unique_ptr<Body> makeBody (vfx::Kind kind)
{
    switch (kind)
    {
        case vfx::Kind::keyMapper: return std::make_unique<KeyMapperBody>();
        case vfx::Kind::colorMapper: return std::make_unique<ColorMapperBody>();
        case vfx::Kind::levelScaler: return std::make_unique<LevelScalerBody>();
        case vfx::Kind::keyboardSplitter: return std::make_unique<KeyboardSplitterBody>();
        case vfx::Kind::envelope: return std::make_unique<EnvelopeBody>();
        case vfx::Kind::sequencer: return std::make_unique<SequencerBody>();
        case vfx::Kind::script: return std::make_unique<ScriptBody>();
        case vfx::Kind::stepArp: return std::make_unique<StepArpBody>();
        case vfx::Kind::euclidArp: return std::make_unique<EuclidArpBody>();
        case vfx::Kind::arpeggiator: return std::make_unique<UnifiedArpBody>();
        case vfx::Kind::noteRange: return std::make_unique<NoteRangeBody>();
        case vfx::Kind::noteTranspose: return std::make_unique<NoteTransposeBody>();
        case vfx::Kind::scaleQuantizer: return std::make_unique<ScaleQuantizerBody>();
        case vfx::Kind::pitchMap: return std::make_unique<PitchMapBody>();
        case vfx::Kind::noteLength:
        case vfx::Kind::noteRepeat:
        case vfx::Kind::noteDelay:
        case vfx::Kind::humanize:
        case vfx::Kind::noteChance: return std::make_unique<NoteTimingBody> (kind);
        case vfx::Kind::chordGenerator:
        case vfx::Kind::diatonicTranspose:
        case vfx::Kind::noteEcho:
        case vfx::Kind::velocityProcessor:
        case vfx::Kind::voiceLimiter:
        case vfx::Kind::noteAlternator:
        case vfx::Kind::midiLfo: case vfx::Kind::midiEnvelope: case vfx::Kind::midiRandom:
        case vfx::Kind::midiSteps: case vfx::Kind::midiCcMap: return std::make_unique<GenerativeBody> (kind);
        case vfx::Kind::modulationMatrix: return std::make_unique<MatrixBody>();
    }
    return std::make_unique<PendingBody>();
}

juce::String description (vfx::Kind kind)
{
    switch (kind)
    {
        case vfx::Kind::keyMapper: return tr ("Maps each played note to other notes: transpose, scales, chords");
        case vfx::Kind::colorMapper: return tr ("Sends each note colour to its own voice output");
        case vfx::Kind::envelope: return tr ("Envelopes and LFOs on the notes' velocity, pitch, pan and Mod X / Y");
        case vfx::Kind::keyboardSplitter: return tr ("Splits the keyboard and the velocity into zones, one output each");
        case vfx::Kind::levelScaler: return tr ("Reshapes the notes' velocity, release, fine pitch, pan and Mod X / Y");
        case vfx::Kind::sequencer: return tr ("Plays step patterns and arpeggios from the held notes");
        case vfx::Kind::script: return tr ("FL's Python note scripts");
        case vfx::Kind::stepArp: return tr ("Arpeggiates the held notes through a step pattern: each step on or off, transposed, with its own velocity and length");
        case vfx::Kind::euclidArp: return tr ("Arpeggiates the held notes on up to three Euclidean rhythms (steps, pulses, rotation) for polyrhythms");
        case vfx::Kind::arpeggiator: return tr ("Standard, step and Euclidean arpeggiation");
        case vfx::Kind::noteRange: return tr ("Block or fold notes into a pitch range");
        case vfx::Kind::noteTranspose: return tr ("Transpose notes by semitones or octaves");
        case vfx::Kind::scaleQuantizer: return tr ("Block or quantize notes to a scale");
        case vfx::Kind::pitchMap: return tr ("Remap each input pitch class independently");
        case vfx::Kind::noteLength: return tr ("Fix, limit or extend note duration");
        case vfx::Kind::noteRepeat: return tr ("Retrigger held notes at a tempo-synced rate");
        case vfx::Kind::noteDelay: return tr ("Delay notes and their releases");
        case vfx::Kind::humanize: return tr ("Vary note timing and velocity");
        case vfx::Kind::noteChance: return tr ("Pass notes with a selected probability");
        case vfx::Kind::chordGenerator: return tr ("Generate chords with inversions and open voicings");
        case vfx::Kind::diatonicTranspose: return tr ("Transpose by degrees of a selected scale and root");
        case vfx::Kind::noteEcho: return tr ("Create delayed note taps with decay, gate and pitch steps");
        case vfx::Kind::velocityProcessor: return tr ("Shape note dynamics with compression, limits and accents");
        case vfx::Kind::voiceLimiter: return tr ("Limit polyphony and restore held notes according to priority");
        case vfx::Kind::noteAlternator: return tr ("Cycle attacks through pitches or MIDI channels");
        case vfx::Kind::midiLfo: return tr ("Generate MIDI CC from a tempo-synced or free-running LFO");
        case vfx::Kind::midiEnvelope: return tr ("Generate MIDI CC from the held notes' ADSR envelope");
        case vfx::Kind::midiRandom: return tr ("Generate deterministic random MIDI CC values");
        case vfx::Kind::midiSteps: return tr ("Sequence up to 16 MIDI CC values");
        case vfx::Kind::midiCcMap: return tr ("Remap an incoming MIDI CC to another controller and range");
        case vfx::Kind::modulationMatrix: return tr ("Route MIDI CC to eight independent modulation outputs and MIDI destinations");
    }
    return {};
}

// ---------------------------------------------------------------------------------------------------------------

class VfxEditor final : public juce::Component, private juce::ChangeListener
{
public:
    VfxEditor (AudioEngine& e, std::function<ChannelDef* (Song&)> l, int c, std::function<std::shared_ptr<Instrument>()> r)
        : engine (e), locate (std::move (l)), channel (c)
    {
        const auto s = state();
        kind = s ? s->kind : vfx::Kind::keyMapper;
        if (s && kind == vfx::Kind::script)
            ensureUniqueTag (s->tag);
        body = makeBody (kind);
        body->edit = [this] (Body::Edit change) { editState ([change] (vfx::State& st) { change (st.fl); }); };
        body->running = std::move (r);
        if (kind == vfx::Kind::modulationMatrix)
        {
            matrixViewport.setViewedComponent (body.get(), false);
            matrixViewport.setScrollBarsShown (true, true);
            addAndMakeVisible (matrixViewport);
        }
        else addAndMakeVisible (*body);

        presetButton.onClick = [this] { showPresetMenu(); };
        ui::setHint (presetButton, tr ("Presets: LYNX SHARE's own and, with FL Studio installed, FL's factory presets"));
        addAndMakeVisible (presetButton);
        for (auto* b : { &prev, &next })
        {
            addAndMakeVisible (b);
            b->setWantsKeyboardFocus (false);
        }
        prev.onClick = [this] { stepPreset (-1); };
        next.onClick = [this] { stepPreset (1); };

        // on a Channel Rack channel: the MIDI port its outputs go out on
        port.setSliderStyle (juce::Slider::IncDecButtons);
        port.setRange (0, 255, 1);
        port.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 48, 22);
        port.onValueChange = [this] { editState ([v = (int) port.getValue()] (vfx::State& st) { st.port = v; }); };
        ui::setHint (port, tr ("Output port: output 1 goes out on this MIDI port, output 2 on the next one…; the plugins and Patchers "
                               "that take that port play it"));
        portLabel.setText (tr ("Output port"), juce::dontSendNotification);
        portLabel.setFont (theme::font (theme::type::small));
        connect.setButtonText (tr ("Send to a plugin..."));
        connect.onClick = [this] { showConnectMenu(); };
        ui::setHint (connect, tr ("Sets a plugin channel's MIDI input port to this port, so it plays what this channel sends"));
        for (juce::Component* comp : { (juce::Component*) &port, (juce::Component*) &portLabel, (juce::Component*) &connect })
        {
            addAndMakeVisible (comp);
            comp->setVisible (channel >= 0);
        }

        engine.addChangeListener (this);
        refresh();
        int width = std::max (620, body->preferredWidth());
        int height = 44 + (channel >= 0 ? 34 : 0) + body->preferredHeight();
        if (kind == vfx::Kind::modulationMatrix)
        {
            // Reserve enough height for the title bar/window frame on small displays.
            if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
            {
                width = std::min (width + 20, std::max (620, display->userArea.getWidth() - 48));
                height = std::min (height + 20, std::max (380, display->userArea.getHeight() - 120));
            }
        }
        setSize (width, height);
    }

    ~VfxEditor() override { engine.removeChangeListener (this); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::colour::bg2);
        // the name, and below it what the plugin does (left of the preset selector)
        auto top = getLocalBounds().removeFromTop (40).reduced (14, 3).withTrimmedRight (280);
        g.setColour (theme::colour::textPrimary);
        g.setFont (theme::font (theme::type::title, true));
        g.drawText (vfx::flName (kind), top.removeFromTop (19), juce::Justification::bottomLeft);
        g.setColour (theme::colour::textSecondary);
        g.setFont (theme::font (theme::type::caption));
        g.drawText (description (kind), top, juce::Justification::centredLeft, true);
        g.setColour (theme::colour::border);
        g.drawHorizontalLine (40, 0.0f, (float) getWidth());
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto top = area.removeFromTop (40).reduced (10, 7);
        next.setBounds (top.removeFromRight (26));
        presetButton.setBounds (top.removeFromRight (210));
        prev.setBounds (top.removeFromRight (26));
        area.removeFromTop (4);
        if (channel >= 0)
        {
            auto row = area.removeFromTop (30).reduced (14, 2);
            portLabel.setBounds (row.removeFromLeft (90));
            port.setBounds (row.removeFromLeft (130));
            row.removeFromLeft (10);
            connect.setBounds (row.removeFromLeft (170));
        }
        if (kind == vfx::Kind::modulationMatrix)
        {
            matrixViewport.setBounds (area);
            body->setSize (std::max (body->preferredWidth(), area.getWidth() - matrixViewport.getScrollBarThickness()),
                           std::max (body->preferredHeight(), area.getHeight() - matrixViewport.getScrollBarThickness()));
        }
        else body->setBounds (area);
    }

private:
    // A VFX Script's editor finds its running instance by the state's tag: a new one when it has none yet or another
    // VFX in the song has the same (a cloned channel)
    static void countTags (const ChannelDef& c, std::uint32_t tag, int& n)
    {
        if (c.instrument == InstrumentKind::vfx)
            if (const auto st = vfx::readState (c.pluginState); st && st->tag == tag)
                ++n;
        for (const auto& node : c.patcher.nodes)
            countTags (node.channel, tag, n);
    }

    void ensureUniqueTag (std::uint32_t tag)
    {
        int n = 0;
        if (tag != 0)
            for (const auto& c : engine.getSong().channels)
                countTags (c, tag, n);
        if (tag != 0 && n <= 1)
            return;
        static std::mt19937 random { std::random_device {}() };
        const auto fresh = (std::uint32_t) (random() | 1u);
        engine.editSong (
            [this, fresh] (Song& song) {
                auto* c = locate (song);
                if (c == nullptr || c->instrument != InstrumentKind::vfx)
                    return;
                if (auto st = vfx::readState (c->pluginState))
                {
                    st->tag = fresh;
                    c->pluginState = vfx::writeState (*st);
                }
            },
            false);
    }

    std::optional<vfx::State> state() const
    {
        const auto* c = cowRead ([&] { return locate (const_cast<Song&> (engine.getSong())); });
        return c != nullptr ? vfx::readState (c->pluginState) : std::nullopt;
    }

    void editState (std::function<void (vfx::State&)> change)
    {
        engine.editSong ([this, change] (Song& song) {
            auto* c = locate (song);
            if (c == nullptr || c->instrument != InstrumentKind::vfx)
                return;
            auto s = vfx::readState (c->pluginState);
            if (! s)
                return;
            change (*s);
            c->pluginState = vfx::writeState (*s);
        });
    }

    struct PresetEntry
    {
        juce::String folder, name;
        std::vector<std::uint8_t> fl; // LYNX's own
        juce::File file;              // FL's
    };

    std::vector<PresetEntry> presets() const
    {
        std::vector<PresetEntry> out;
        for (auto& p : vfx::builtInPresets (kind))
            out.push_back ({ juce::String::fromUTF8 (p.folder.c_str()), juce::String::fromUTF8 (p.name.c_str()), std::move (p.fl), {} });
        if (vfx::isNativeNoteEffect (kind))
            return out;
        const auto roots = findFlStudioRoots();
        if (! roots.data.empty())
        {
            const auto base = juce::File (juce::String::fromUTF8 (roots.data.c_str())).getChildFile ("Patches/Plugin presets/Effects").getChildFile (vfx::flName (kind));
            auto files = base.findChildFiles (juce::File::findFiles, true, "*.fst");
            std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) { return a.getFullPathName().compareNatural (b.getFullPathName()) < 0; });
            for (const auto& f : files)
            {
                const auto folder = f.getParentDirectory() == base ? juce::String() : f.getParentDirectory().getFileName();
                out.push_back ({ "FL Studio" + (folder.isEmpty() ? juce::String() : " / " + folder), f.getFileNameWithoutExtension(), {}, f });
            }
            // the Sequencer's factory programs are one bank: the state of FL's plugin database entry
            const auto bank = juce::File (juce::String::fromUTF8 (roots.data.c_str())).getChildFile ("Patches/Plugin database/Effects/Patcher/VFX Sequencer.fst");
            if (kind == vfx::Kind::sequencer && bank.existsAsFile())
                out.push_back ({ "FL Studio", tr ("Factory bank"), {}, bank });
        }
        return out;
    }

    void apply (const PresetEntry& p)
    {
        auto fl = p.fl;
        if (p.file != juce::File())
        {
            juce::MemoryBlock data;
            if (! p.file.loadFileAsData (data))
                return;
            const auto* bytes = static_cast<const std::uint8_t*> (data.getData());
            const auto state = vfx::stateFromFlPreset (std::vector<std::uint8_t> (bytes, bytes + data.getSize()), kind);
            if (! state)
                return;
            fl = *state;
        }
        presetName = p.name;
        editState ([fl] (vfx::State& st) { st.fl = fl; });
        presetButton.setButtonText (presetName);
    }

    void showPresetMenu()
    {
        const auto all = presets();
        juce::PopupMenu menu;
        menu.addItem (tr ("Default"), [this] {
            presetName = tr ("Default");
            editState ([k = kind] (vfx::State& st) { st.fl = vfx::defaultState (k); });
            presetButton.setButtonText (presetName);
        });
        std::map<juce::String, juce::PopupMenu> folders;
        std::vector<juce::String> order;
        for (std::size_t i = 0; i < all.size(); ++i)
        {
            const auto folder = all[i].folder.isEmpty() ? tr ("Presets") : all[i].folder;
            if (! folders.count (folder))
                order.push_back (folder);
            folders[folder].addItem (all[i].name, [this, entry = all[i]] { apply (entry); });
        }
        for (const auto& f : order)
            menu.addSubMenu (f, folders[f]);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetButton));
    }

    void stepPreset (int delta)
    {
        const auto all = presets();
        if (all.empty())
            return;
        int at = -1;
        for (int i = 0; i < (int) all.size(); ++i)
            if (all[(std::size_t) i].name == presetName)
                at = i;
        at = at < 0 ? (delta > 0 ? 0 : (int) all.size() - 1) : (at + delta + (int) all.size()) % (int) all.size();
        apply (all[(std::size_t) at]);
    }

    void showConnectMenu()
    {
        juce::PopupMenu menu;
        const auto& song = engine.getSong();
        const auto s = state();
        const auto p = s ? s->port : 0;
        for (int c = 0; c < (int) song.channels.size(); ++c)
            if (song.channels[(std::size_t) c].instrument == InstrumentKind::plugin)
                menu.addItem (juce::String::fromUTF8 (song.channels[(std::size_t) c].name.c_str()), true,
                              song.channels[(std::size_t) c].plugin.midiInPort == p, [this, c, p] {
                                  engine.editSong ([c, p] (Song& song) {
                                      auto& in = song.channels[(std::size_t) c].plugin.midiInPort;
                                      in = in == p ? -1 : p;
                                  });
                              });
        if (menu.getNumItems() == 0)
            menu.addItem (tr ("(no plugin channel in the Channel Rack)"), false, false, [] {});
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&connect));
    }

    void refresh()
    {
        const auto s = state();
        if (! s)
            return;
        body->setTag (s->tag);
        body->refresh (s->fl);
        port.setValue (s->port, juce::dontSendNotification);
        if (presetName.isEmpty())
            presetButton.setButtonText (tr ("Presets"));
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

    AudioEngine& engine;
    std::function<ChannelDef* (Song&)> locate;
    int channel;
    vfx::Kind kind;
    std::unique_ptr<Body> body;
    juce::Viewport matrixViewport;
    juce::TextButton presetButton, prev { juce::String::fromUTF8 ("\xe2\x97\x80") }, next { juce::String::fromUTF8 ("\xe2\x96\xb6") };
    juce::String presetName;
    juce::Slider port;
    juce::Label portLabel;
    juce::TextButton connect;
};
} // namespace

std::unique_ptr<juce::Component> makeVfxEditor (AudioEngine& engine, std::function<ChannelDef* (Song&)> locate, int channel,
                                                std::function<std::shared_ptr<Instrument>()> running)
{
    return std::make_unique<VfxEditor> (engine, std::move (locate), channel, std::move (running));
}

std::unique_ptr<juce::Component> makeVfxEditor (AudioEngine& engine, int channel)
{
    return makeVfxEditor (
        engine,
        [channel] (Song& song) -> ChannelDef* {
            return channel >= 0 && channel < (int) song.channels.size() ? &song.channels[(std::size_t) channel] : nullptr;
        },
        channel, [&engine, channel] { return engine.getChannelInstrument (channel); });
}
} // namespace lynx
