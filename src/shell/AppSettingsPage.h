#pragma once
#include "ShellPalette.h"
#include "../EZHotkeySettings.h"
#include "../ui/Ezs041Layout.h"
#include "../ui/Draw.h"
#include "../EZEdition.h"
#include "../ChannelLabels.h"
#include "../FirstStartMark.h"

// EZS-010 enables automatic launch after the EZS-015 cutover passes.
// Hotkey rows show stable action IDs, the saved chord, and the live status of each registration.
// While no HotkeySettings is attached (a host that has not started shortcuts yet) rows are stored only.
// Personal keeps its legacy document offsets.
namespace ez::shell {
// Legacy Settings offsets in page-document coordinates. Console anchors the second column.
inline constexpr std::array<ui::Ezs041NamedRect, 12> ezs041AppSettingsRects{{
    {"settings.content",{0,0,640,700}}, {"settings.appearance",{30,94,300,34}},
    {"settings.detail",{30,56,300,34}}, {"settings.startup.0",{24,104,480,24}},
    {"settings.startup.1",{24,134,480,24}}, {"settings.hotkeys.0",{24,290,360,24}},
    {"settings.hotkeys.1",{390,290,110,24}}, {"settings.hotkeys.2",{510,290,80,24}},
    {"settings.hotkeys.row",{566,406,26,22}}, {"settings.appearance.theme",{30,132,300,34}},
    {"settings.appearance.toggles",{34,170,300,29}},
    {"settings.appearance.customize",{30,203,300,33}}
}};

// reference::State <-> the plain settings the hotkey layer saves.
inline ezsound::hotkeys::Persisted persistedFrom(const State& state) {
    ezsound::hotkeys::Persisted out;
    for (const auto& row : state.hotkeys) out.chords[row.first.toStdString()] = row.second.toStdString();
    out.enabled = state.hotkeysEnabled;
    for (const auto& name : state.gameExecutables) out.games.emplace_back(name.toWideCharPointer());
    out.version = state.hotkeyVersion;
    return out;
}
// Saves atomically. On a failed write the state is put back and false is returned.
inline bool storeHotkeys(State& state, const ezsound::hotkeys::Persisted& next) {
    const auto before = state;
    state.hotkeys.clear();
    for (const auto& row : next.chords) state.hotkeys[juce::String(row.first)] = juce::String(row.second);
    state.hotkeysEnabled = next.enabled;
    state.gameExecutables.clear();
    for (const auto& name : next.games) state.gameExecutables.push_back(juce::String(name.c_str()));
    state.hotkeyVersion = next.version;
    if (state.save()) return true;
    state = before;
    return false;
}

class AppSettingsPage final : public ui::Ezs041Viewport {
public:
    static constexpr int leftWidth = ezs041AppSettingsRects[0].rect.getWidth();
    AppSettingsPage(State& saved) : content(saved) {
        setName("Settings");
        setTitle("Settings");
        setViewedComponent(&content, false);
        setScrollBarsShown(true, false);
        getVerticalScrollBar().setAutoHide(true);
        setScrollBarThickness(10);
        setInterceptsMouseClicks(true, true);
        content.guideButton.onClick = [this] { if (onShowGuide) onShowGuide(); };
    }
    std::function<void()> onShowGuide;
    void setPublicControls(juce::ToggleButton& startup, juce::ComboBox& theme,
                           juce::ToggleButton& glass, juce::ToggleButton& characters,
                           juce::TextButton& customize) {
        content.startWithWindows = &startup;
        content.appearance = {&theme, &glass, &characters, &customize};
        content.addAndMakeVisible(startup);
        for (auto* control : content.appearance) content.addAndMakeVisible(control);
        content.resized();
    }
    bool usesColumns() const { return content.columns; }
    bool checkPublicLayout() {
        const bool needsScroll = content.getHeight() > getHeight();
        if (content.roomy() && (needsScroll || getHeight() - content.height() >= content.shortcutPitch()))
            return false;
        const auto visible = getViewArea();
        if (getHorizontalScrollBar().isVisible() ||
            getVerticalScrollBar().isVisible() != needsScroll ||
            content.getWidth() != visible.getWidth() || !content.checkPublicLayout()) return false;
        const auto position = getViewPosition();
        setViewPosition(0, content.getHeight());
        const bool reachesEnd = getViewArea().getBottom() >= content.getHeight();
        setViewPosition(position);
        return reachesEnd;
    }
    void setVersion(const juce::String& v) { content.version = v; content.repaint(); }
    void setLayout(const juce::StringArray& channelIds, const juce::StringArray& channelLabels) {
        content.build(channelIds, channelLabels);
    }
    // Attach the running shortcut service. Pass null before it is destroyed.
    void setHotkeys(ezsound::hotkeys::HotkeySettings* settings) { content.attach(settings); }
    // Call from a UI timer: repaint the live row status.
    void refreshHotkeyStatus() { content.refreshStatus(); }
    int hotkeyRowCount() const { return int(content.rows.size()); }
    bool offersOnlyMuteShortcuts() const {
        for (const auto& row : content.rows)
            if (!row.header && !row.key.startsWith("mute:")) return false;
        return content.rows.size() == size_t(::ez::edition::stripCount + 1);
    }
    bool offersDspShortcuts() const {
        for (const auto& row : content.rows) if (row.key.startsWith("dsp:")) return true;
        return false;
    }
    juce::ToggleButton& hotkeysOffToggle() { return content.hotkeysOff; }
    juce::TextButton& retryButton() { return content.retry; }
    void setTokens(const ui::Tokens& tokens,bool modern) {
        content.tokens=tokens;
        content.tokens.scale=1.f;
        if (modern) enableEzs041Scrolling();
        setScrollBarThickness(ui::ezs041Px(10,content.scale));
        resized();
        content.resized();
        content.repaint();
    }
    void resized() override {
        juce::Viewport::resized();
        const int widthWithGutter = juce::jmax(0, getWidth() - getScrollBarThickness());
        // Use the same breakpoint before and after a vertical bar appears.
        content.columns = widthWithGutter >= ui::ezs041Px(930, content.scale);
        content.viewportHeight = getHeight();
        const int documentHeight = ui::ezs041Px(content.height(), content.scale);
        content.setSize(documentHeight > getHeight() ? widthWithGutter : getWidth(), documentHeight);
        content.resized();
    }

private:
    struct Content final : juce::Component {
        struct Row { juce::String key, label; bool header = false; };
        State& saved;
        ezsound::hotkeys::HotkeySettings* hotkeys = nullptr;
        juce::String version;
        std::vector<Row> rows;
        juce::OwnedArray<juce::TextButton> plus;
        juce::ToggleButton hotkeysOff{"Turn all shortcuts off"};
        juce::TextButton retry{"Retry"}, gameList{"Game list..."};
        juce::TextButton guideButton{ez::tour::showGuideText};
        juce::Label legal;
        static constexpr auto legalText =
            "Copyright (C) 2026 the EZ Sound project (bs-gitem on GitHub)\n"
            "Based on FxSound, Copyright (C) 2025 FxSound LLC. Changed in 2026.\n"
            "Free software under the GNU AGPL, version 3. You may share and change it.\n"
            "No warranty. License: LICENSE. Credits: THIRD-PARTY-NOTICES.txt.\n"
            "Source code: ezSound-source.zip. All three are in the EZ Sound folder.";
        juce::Component* startWithWindows = nullptr;
        std::array<juce::Component*, 4> appearance{};
        bool columns = false;
        int viewportHeight = 0;
        static constexpr int margin = 12, padding = 16, startupHeight = 112,
                             appearanceHeight = 146, legalHeight = 122, shortcutIntro = 105, rowH = 36;
        static constexpr auto shortcutNote =
            "Shortcuts pause while a game on the list is active or when Windows cannot tell which app is active.";
        struct Panels {
            juce::Rectangle<int> startup, appearance, shortcuts, legal;
        };
        bool roomy() const { return columns && viewportHeight >= 740; }
        int controlHeight() const { return roomy() ? 46 : 28; }
        int shortcutTop() const { return roomy() ? 147 : shortcutIntro; }
        int shortcutPitch() const {
            if (!roomy()) return rowH;
            return (viewportHeight - 3 * margin - 206 - shortcutTop() - padding)
                / juce::jmax(1, int(rows.size()));
        }
        Panels panels() const {
            const int width = juce::jmax(0, int(getWidth() / scale) - 2 * margin);
            const int firstWidth = columns ? (width - margin) / 2 : width;
            const int shortcutsHeight = shortcutTop() + int(rows.size()) * shortcutPitch() + padding;
            const int startupCardHeight = roomy() ? (shortcutsHeight - margin) * 2 / 5 : startupHeight;
            const int appearanceCardHeight = roomy() ? shortcutsHeight - margin - startupCardHeight : appearanceHeight;
            const juce::Rectangle<int> startupCard{margin, margin, firstWidth, startupCardHeight};
            const auto appearanceCard = startupCard.withY(startupCard.getBottom() + margin).withHeight(appearanceCardHeight);
            const int shortcutX = columns ? startupCard.getRight() + margin : margin;
            const int shortcutY = columns ? margin : appearanceCard.getBottom() + margin;
            const juce::Rectangle<int> shortcutCard{shortcutX, shortcutY, width + margin - shortcutX,
                shortcutsHeight};
            const juce::Rectangle<int> legalCard{margin, juce::jmax(appearanceCard.getBottom(), shortcutCard.getBottom()) + margin,
                width, roomy() ? 206 : legalHeight};
            return {startupCard, appearanceCard, shortcutCard, legalCard};
        }
        juce::Rectangle<int> shortcutRow(const Panels& layout, int index) const {
            return layout.shortcuts.reduced(padding, 0).withY(layout.shortcuts.getY() + shortcutTop() + index * shortcutPitch())
                .withHeight(shortcutPitch() - (roomy() ? 6 : 3));
        }
        juce::Rectangle<int> shortcutButton(const Panels& layout, int index) const {
            auto row = shortcutRow(layout, index).reduced(3).removeFromRight(roomy() ? 46 : 28);
            return row.withSizeKeepingCentre(row.getWidth(), juce::jmin(row.getHeight(), controlHeight()));
        }
        double scale = 1.0;
        ui::Tokens tokens=ui::Tokens::shell();

        explicit Content(State& s) : saved(s) {
            guideButton.setTitle(ez::tour::showGuideText);
            addAndMakeVisible(guideButton);
            legal.setText(legalText, juce::dontSendNotification);
            legal.setTitle("Legal");
            legal.setComponentID("public-legal");
            legal.setJustificationType(juce::Justification::topLeft);
            legal.setMinimumHorizontalScale(1.f);
            addAndMakeVisible(legal);
            hotkeysOff.setToggleState(!saved.hotkeysEnabled, juce::dontSendNotification);
            hotkeysOff.onClick = [this] { setOff(hotkeysOff.getToggleState()); };
            retry.setTitle("Retry keyboard shortcuts");
            retry.onClick = [this] { if (hotkeys) hotkeys->retry(); refreshStatus(); };
            gameList.setTitle("Edit the games that pause shortcuts");
            gameList.onClick = [this] { editGames(); };
            for (auto* c : std::initializer_list<juce::Component*>{&hotkeysOff, &retry, &gameList}) addAndMakeVisible(c);
        }
        int height() const { return panels().legal.getBottom() + margin; }

        void attach(ezsound::hotkeys::HotkeySettings* settings) {
            hotkeys = settings;
            hotkeysOff.setToggleState(!saved.hotkeysEnabled, juce::dontSendNotification);
            refreshStatus();
        }
        void refreshStatus() { repaint(); }

        void build(const juce::StringArray& channelIds, const juce::StringArray& channelLabels
        ) {
            rows.clear();
            plus.clear();
            rows.push_back({{}, "MUTE SHORTCUTS", true});
            for (int i = 0; i < channelIds.size(); ++i)
                if (::ez::edition::hasStrip(ChannelLabels::ids().indexOf(channelIds[i])))
                    rows.push_back({"mute:" + channelIds[i], "Mute or unmute " + channelLabels[juce::jmin(i, channelLabels.size() - 1)]});
            for (size_t i = 0; i < rows.size(); ++i) {
                auto* b = plus.add(new juce::TextButton("+"));
                b->setVisible(!rows[i].header);
                if (!rows[i].header) {
                    b->setName("Hotkey " + rows[i].label);
                    b->setTitle("Set shortcut for " + rows[i].label);
                    b->onClick = [this, i] { assign(i); };
                    addAndMakeVisible(b);
                }
            }
            if (auto* vp = findParentComponentOfClass<AppSettingsPage>()) vp->resized();
            resized();
            repaint();
        }
        void say(const juce::String& message) {
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon, "Shortcut", message);
        }
        void setOff(bool off) {
            if (!hotkeys) {
                saved.hotkeysEnabled = !off;
                if (!saved.save()) {
                    saved.hotkeysEnabled = off;
                    say("Couldn't save the shortcut setting. Try again.");
                }
            } else {
                const auto result = hotkeys->setEnabled(!off);
                if (result.status == ezsound::hotkeys::Status::saveFailed || result.status == ezsound::hotkeys::Status::notOwner)
                    say(juce::String(std::string(ezsound::hotkeys::statusMessage(result.status))));
            }
            hotkeysOff.setToggleState(!saved.hotkeysEnabled, juce::dontSendNotification);
            repaint();
        }
        void editGames() {
            juce::String current;
            for (const auto& name : saved.gameExecutables) current += name + "\n";
            juce::AlertWindow form("Game list", "Shortcuts pause while one of these programs has focus. One executable name per line, for example Game-Win64-Shipping.exe.", juce::AlertWindow::NoIcon);
            form.addTextEditor("games", current.trim(), "Games");
            form.getTextEditor("games")->setMultiLine(true, false);
            form.getTextEditor("games")->setReturnKeyStartsNewLine(true);
            form.getTextEditor("games")->setSize(380, 120);
            form.addButton("Save", 1);
            form.addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
            if (form.runModalLoop() != 1) return;
            std::vector<std::wstring> names;
            for (const auto& line : juce::StringArray::fromLines(form.getTextEditorContents("games")))
                names.emplace_back(line.trim().toWideCharPointer());
            if (!hotkeys) {
                const auto checked = ezsound::hotkeys::validateGames(names);
                if (!checked.ok) { say(checked.message); return; }
                auto next = persistedFrom(saved);
                next.games = checked.names;
                if (!storeHotkeys(saved, next)) say("Couldn't save the game list. Try again.");
            } else if (const auto result = hotkeys->setGames(names); !result.ok) {
                say(result.message);
            }
            repaint();
        }
        void assign(size_t i) {
            const auto& key = rows[i].key;
            const std::string id = key.toStdString();
            if (saved.hotkeys.count(key)) {
                if (hotkeys) {
                    const auto result = hotkeys->clear(id);
                    if (!result) say(juce::String(std::string(ezsound::hotkeys::statusMessage(result.status))));
                } else {
                    auto next = persistedFrom(saved);
                    next.chords.erase(id);
                    if (!storeHotkeys(saved, next)) say("Couldn't save the shortcut. Try again.");
                }
            } else {
                juce::AlertWindow form("Keyboard shortcut", "Type a shortcut such as Ctrl+Alt+F13, then choose Save.", juce::AlertWindow::NoIcon);
                form.addTextEditor("key", {}, "Shortcut");
                form.addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
                form.addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
                if (form.runModalLoop() == 1 && form.getTextEditorContents("key").trim().isNotEmpty()) {
                    const auto text = form.getTextEditorContents("key").trim().toStdString();
                    if (hotkeys) {
                        const auto result = hotkeys->assign(id, text);
                        if (!result) say(juce::String(std::string(ezsound::hotkeys::statusMessage(result.status))));
                    } else {
                        // No shortcut service in this host: keep the text. It registers when a host that owns shortcuts starts.
                        auto next = persistedFrom(saved);
                        next.chords[id] = text;
                        if (!storeHotkeys(saved, next)) say("Couldn't save the shortcut. Try again.");
                    }
                }
            }
            resized();
            repaint();
        }
        void resized() override {
            const auto place = [this](juce::Component& c,juce::Rectangle<int> rect) {
                c.setBounds(ui::ezs041ScaleRect(rect,scale));
            };
            if (getWidth() <= 0) return;
            const auto layout = panels();
            const int controls = controlHeight();
            const int space = roomy() ? 18 : 4;
            const auto controlArea = [this](juce::Rectangle<int> card, int defaultTop, int rowsHeight) {
                return card.reduced(padding, 0).withTrimmedTop(roomy()
                    ? juce::jmax(defaultTop, (card.getHeight() - rowsHeight + 36) / 2) : defaultTop);
            };
            auto startupArea = controlArea(layout.startup, 40, 2 * controls + space);
            if (startWithWindows) place(*startWithWindows, startupArea.removeFromTop(controls));
            place(guideButton, startupArea.withTrimmedTop(space).withHeight(controls));

            auto appearanceArea = controlArea(layout.appearance, 38, 3 * controls + 2 * space);
            if (appearance.front()) {
                place(*appearance[0], appearanceArea.removeFromTop(roomy() ? controls : 30));
                if (roomy()) appearanceArea.removeFromTop(space);
                auto toggles = appearanceArea.removeFromTop(roomy() ? controls : 34);
                if (!roomy()) toggles = toggles.reduced(0, 3);
                place(*appearance[1], toggles.removeFromLeft(roomy() ? 176 : 132));
                place(*appearance[2], toggles);
                if (roomy()) appearanceArea.removeFromTop(space);
                place(*appearance[3], appearanceArea.removeFromTop(controls));
            }
            auto shortcutActions = layout.shortcuts.reduced(padding, 0).withTrimmedTop(roomy() ? 46 : 36).withHeight(controls);
            place(retry, shortcutActions.removeFromRight(68));
            shortcutActions.removeFromRight(6);
            place(gameList, shortcutActions.removeFromRight(96));
            shortcutActions.removeFromRight(8);
            place(hotkeysOff, shortcutActions);
            place(legal, layout.legal.reduced(padding, 0).withTrimmedTop(roomy() ? 54 : 35).withTrimmedBottom(12));
            legal.setColour(juce::Label::textColourId,tokens.textMain);
            legal.setFont(tokens.ui(roomy() ? 17.f : 13.f));
            for (size_t i = 0; i < rows.size(); ++i) {
                auto* b = plus[int(i)];
                if (rows[i].header) { b->setBounds(0, 0, 0, 0); continue; }
                place(*b, shortcutButton(layout, int(i)));
                b->setButtonText(saved.hotkeys.count(rows[i].key) ? juce::String(juce::CharPointer_UTF8("\xe2\x88\x92")) : "+");
                const auto chord = saved.hotkeys.find(rows[i].key);
                const bool assigned = chord != saved.hotkeys.end();
                b->setTitle((assigned ? "Remove shortcut for " : "Set shortcut for ") + rows[i].label);
                b->setTooltip(assigned ? chord->second : juce::String());
            }
        }
        bool checkPublicLayout() const {
            const auto layout = panels();
            const auto px = [this](juce::Rectangle<int> rect) { return ui::ezs041ScaleRect(rect, scale); };
            const std::array cards{px(layout.startup), px(layout.appearance), px(layout.shortcuts), px(layout.legal)};
            for (size_t i = 0; i < cards.size(); ++i) {
                if (cards[i].isEmpty() || !getLocalBounds().contains(cards[i])) return false;
                for (size_t j = i + 1; j < cards.size(); ++j)
                    if (cards[i].intersects(cards[j])) return false;
            }
            if (columns ? cards[0].getY() != cards[2].getY() : cards[1].getBottom() >= cards[2].getY())
                return false;
            const auto fits = [](const juce::Component* control, juce::Rectangle<int> card) {
                return control && control->isVisible() && !control->getBounds().isEmpty() && card.contains(control->getBounds());
            };
            if (!fits(startWithWindows, cards[0]) || !fits(&guideButton, cards[0]) || !fits(&legal, cards[3]))
                return false;
            for (auto* control : appearance) if (!fits(control, cards[1])) return false;
            for (const auto* control : std::array<const juce::Component*, 3>{&retry, &gameList, &hotkeysOff})
                if (!fits(control, cards[2])) return false;
            for (size_t i = 0; i < rows.size(); ++i) {
                if (rows[i].header) continue;
                if (!fits(plus[int(i)], px(shortcutRow(layout, int(i))))) return false;
            }
            for (int i = 0; i < getNumChildComponents(); ++i) {
                const auto* control = getChildComponent(i);
                if (!control->isVisible()) continue;
                for (int j = i + 1; j < getNumChildComponents(); ++j) {
                    const auto* other = getChildComponent(j);
                    if (other->isVisible() && control->getBounds().intersects(other->getBounds())) return false;
                }
            }
            return true;
        }
        void paint(juce::Graphics& g) override {
            g.addTransform(juce::AffineTransform::scale(float(scale)));
            const auto layout = panels();
            const auto panel = [&](juce::Rectangle<int> bounds, const juce::String& title) {
                ui::paintSurface(g, bounds.toFloat(), tokens.radiusLarge, ui::Level::panel, tokens);
                g.setColour(tokens.textMain);
                g.setFont(tokens.header(roomy() ? 23.f : 17.f));
                g.drawText(title, bounds.reduced(padding, 0).withTrimmedTop(8).withHeight(roomy() ? 32 : 24),
                           juce::Justification::centredLeft);
            };
            panel(layout.startup, "Startup and guide");
            panel(layout.appearance, "Appearance");
            panel(layout.shortcuts, "Keyboard shortcuts");
            panel(layout.legal, "Legal");
            g.setColour(tokens.textDim);
            g.setFont(tokens.ui(roomy() ? 17.f : 13.f));
            g.drawText("EZ Sound " + version, layout.startup.reduced(padding, 0).withTrimmedTop(8).withHeight(roomy() ? 32 : 24),
                       juce::Justification::centredRight);
            g.drawFittedText(shortcutNote, layout.shortcuts.reduced(padding, 0).withTrimmedTop(roomy() ? 100 : 68).withHeight(42),
                             juce::Justification::topLeft, 2, 1.f);
            for (size_t i = 0; i < rows.size(); ++i) {
                const auto& r = rows[i];
                const auto rowBounds = shortcutRow(layout, int(i));
                if (r.header) {
                    g.setColour(tokens.textMain);
                    g.setFont(tokens.bold(14));
                    g.drawText(r.label, rowBounds, juce::Justification::centredLeft);
                } else {
                    // A mute row has its channel's tint and bar; the other rows have the panel's colour.
                    const int index = r.key.startsWith("mute:") ? ChannelLabels::ids().indexOf(r.key.substring(5)) : -1;
                    const auto channel = index >= 0 && index <= int(ui::Channel::chat) ? ui::Channel(index) : ui::Channel::browser;
                    const auto& tint = tokens.channel(channel);
                    const auto row = rowBounds.toFloat();
                    auto textArea = rowBounds.withTrimmedLeft(12).withRight(shortcutButton(layout,int(i)).getX()-8);
                    const auto it = saved.hotkeys.find(r.key);
                    const auto status = hotkeys && it != saved.hotkeys.end()
                        ? hotkeys->status(r.key.toStdString()).status : ezsound::hotkeys::Status::ok;
                    const auto statusArea = status == ezsound::hotkeys::Status::ok
                        ? juce::Rectangle<int>() : textArea.removeFromBottom(roomy() ? 21 : 16);
                    const auto detail = textArea.removeFromRight(textArea.getWidth() / 2);
                    ui::fillRound(g, row, 5.f, tint.well);
                    ui::strokeRound(g, row, 5.f, tint.line.withAlpha(.4f), 1.f);
                    g.setColour(tint.line);
                    g.fillRect(rowBounds.getX() + 5, rowBounds.getY() + 5, 3, rowBounds.getHeight() - 10);
                    g.setColour(tokens.textMain);
                    g.setFont(tokens.ui(roomy() ? 18.f : 15.f));
                    g.drawFittedText(r.label, textArea, juce::Justification::centredLeft, 2, 1.f);
                    if (!statusArea.isEmpty()) {
                        g.setColour(status == ezsound::hotkeys::Status::clash || status == ezsound::hotkeys::Status::invalidChord
                                    || status == ezsound::hotkeys::Status::releaseFailed
                                    ? ui::readableOn(tokens.red, tint.well, tokens) : tokens.textDim);
                        g.setFont(tokens.ui(13));
                        g.drawFittedText(juce::String(std::string(ezsound::hotkeys::statusMessage(status))),
                                         statusArea, juce::Justification::centredLeft, 1, 1.f);
                    }
                    if (it != saved.hotkeys.end()) {
                        g.setColour(ui::readableOn(tokens.teal, tint.well, tokens));
                        g.setFont(tokens.ui(15));
                        g.drawFittedText(it->second, detail, juce::Justification::centredRight, 1, 1.f);
                    }
                }
            }
        }
    } content;
};
}
