#pragma once
#include "EZEdition.h"
#include <JuceHeader.h>
#include <cstdio>
#include <set>
#include "ChannelLabels.h"
#include "AppRouter.h"
#include "EZStyle.h"
#include "EZAccessibleCombo.h"
#include "ui/All.h"
#include "mix/WindowsSessionVolume.h"
#include <cmath>
#include <winver.h>
#pragma comment(lib, "Version.lib")

namespace ez::apps {

class AssignmentsView : public juce::Component {
    using String = juce::String;
    using Component = juce::Component;
    using Tokens = ui::Tokens;
    static constexpr const char* dragPrefix = "ezsound-app:";
    static constexpr int unassign = ChannelLabels::count + 1;

    struct RowData {
        String name, channel;
        juce::Image icon;
        float peak{};
        bool active{};
    };

    class Row final : public juce::TextButton {
    public:
        Row(AssignmentsView& owner, String key, bool compact)
            : view(owner), exe(std::move(key)), compactRow(compact) {
            setName("chip:" + exe);
            setComponentID((compactRow ? "strip.app." : "assignments.app.") + exe);
            setWantsKeyboardFocus(true);
            setMouseCursor(juce::MouseCursor::PointingHandCursor);
            setViewportIgnoreDragFlag(true);
            onClick = [this] { view.openMoveMenu(*this); };
            if (compactRow) {
                addAndMakeVisible(removeButton);
                removeButton.setViewportIgnoreDragFlag(true);
                removeButton.onClick = [this] {
                    const Component::SafePointer<Row> safe(this);
                    juce::MessageManager::callAsync([safe] {
                        if (safe) safe->view.moveApp(safe->exe, unassign);
                    });
                };
            }
        }
        void update(RowData next) {
            if (next.name != data.name || next.channel != data.channel || next.active != data.active) {
                const auto caption = "Move to: " + next.name;
                setButtonText(caption);
                setTitle(caption);
                setDescription(view.channelLabel(next.channel) + (next.active ? "" : ", idle"));
                setTooltip(next.name + " - " + getDescription());
                if (compactRow) {
                    const auto remove = "Remove " + next.name + " from " + view.channelLabel(next.channel);
                    removeButton.setTitle(remove);
                    removeButton.setTooltip(remove);
                }
                repaint();
            }
            if (next.peak != data.peak || !(next.icon == data.icon)) repaint();
            data = std::move(next);
        }
        void paintButton(juce::Graphics& g, bool hover, bool down) override {
            const auto& t = view.tokens;
            auto frame = getLocalBounds().toFloat().reduced(1.f);
            ui::paintCutPanel(g, frame, 5.f, hover || down ? t.raised : t.well,
                              hasKeyboardFocus(true) ? t.focus : t.edge, 1.f);
            auto area = frame.reduced(compactRow ? 3.f : 6.f, 0.f);
            if (compactRow) area.setRight(float(removeButton.getX()) - 2.f);
            const auto iconArea = compactRow && area.getWidth() < 108.f ? juce::Rectangle<float>{}
                : area.removeFromLeft(18.f).withSizeKeepingCentre(16.f, 16.f);
            if (!iconArea.isEmpty() && data.icon.isValid()) {
                g.setOpacity(data.active ? 1.f : .5f);
                g.drawImageWithin(data.icon, int(iconArea.getX()), int(iconArea.getY()), 16, 16,
                                  juce::RectanglePlacement::centred);
                g.setOpacity(1.f);
            } else if (!iconArea.isEmpty()) {
                ui::Icon::draw(g, "monitor", iconArea, t.textDim);
            }
            if (!compactRow) {
                auto more = area.removeFromRight(60.f);
                ui::drawText(g, "Move to", more, t.ui(13.f), t.textMain, juce::Justification::centred);
                const auto index = ChannelLabels::ids().indexOf(data.channel);
                const auto c = t.channel(ui::Channel(juce::jmax(0, index)));
                auto tag = area.removeFromRight(106.f).reduced(3.f, 5.f);
                const auto fill = index < 0 ? t.panel : c.header;
                ui::paintCutPanel(g, tag, 4.f, fill, index < 0 ? t.edge : c.line, 1.f);
                ui::drawText(g, view.channelLabel(data.channel), tag.reduced(4.f, 0.f), t.ui(13.f),
                             ui::textOn(fill, t), juce::Justification::centred);
                auto meter = area.removeFromRight(64.f).reduced(5.f, 0.f).withSizeKeepingCentre(54.f, 5.f);
                g.setColour(t.panel);
                g.fillRect(meter);
                g.setColour(index < 0 ? t.teal : c.line);
                g.fillRect(meter.withWidth(meter.getWidth() * std::sqrt(data.peak)));
            }
            g.setFont(t.ui(compactRow ? 13.f : 14.f));
            g.setColour(data.active ? t.textMain : t.textDim);
            g.drawFittedText(data.name, area.reduced(compactRow ? 0.f : 4.f, 0.f).toNearestInt(),
                             juce::Justification::centredLeft, 1, 1.f);
        }
        void resized() override {
            if (compactRow) removeButton.setBounds(getLocalBounds().withTrimmedRight(3).removeFromRight(24).reduced(0,2));
        }
        bool keyPressed(const juce::KeyPress& key) override {
            if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey) {
                view.openMoveMenu(*this);
                return true;
            }
            return juce::TextButton::keyPressed(key);
        }
        void focusGained(juce::Component::FocusChangeType type) override {
            juce::TextButton::focusGained(type);
            if (onFocus) onFocus();
        }
        void mouseDown(const juce::MouseEvent& e) override {
            dragged = false;
            juce::TextButton::mouseDown(e);
        }
        void mouseDrag(const juce::MouseEvent& e) override {
            if (dragged || !e.mods.isLeftButtonDown() || e.getDistanceFromDragStart() < 5) return;
            if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor(this)) {
                if (container->isDragAndDropActive()) return;
                dragged = true;
                setState(buttonNormal);
                container->startDragging(String(dragPrefix) + exe, this);
            }
        }
        void mouseUp(const juce::MouseEvent& e) override {
            if (!dragged) juce::TextButton::mouseUp(e);
        }

        AssignmentsView& view;
        const String exe;
        const bool compactRow;
        RowData data;
        juce::TextButton removeButton{"X"};
        bool dragged{};
        std::function<void()> onFocus;
    };

    class Rows final : public juce::Component {
    public:
        Rows(AssignmentsView& view, bool compact) : owner(view), compactRow(compact) {
            viewport.setViewedComponent(&content, false);
            viewport.setScrollBarsShown(true, false);
            addAndMakeVisible(viewport);
        }
        void update(const std::map<String, RowData>& desired) {
            bool relayout = false;
            for (auto it = rows.begin(); it != rows.end();) {
                if (!desired.count(it->first)) {
                    it = rows.erase(it);
                    relayout = true;
                } else {
                    ++it;
                }
            }
            for (const auto& [key, value] : desired) {
                auto& row = rows[key];
                if (!row) {
                    row = std::make_unique<Row>(owner, key, compactRow);
                    auto* inserted = row.get();
                    row->onFocus = [this, inserted] {
                        const auto current = viewport.getViewArea();
                        if (inserted->getY() < current.getY()) viewport.setViewPosition(0, inserted->getY());
                        else if (inserted->getBottom() > current.getBottom())
                            viewport.setViewPosition(0, inserted->getBottom()-current.getHeight());
                    };
                    content.addAndMakeVisible(*row);
                    relayout = true;
                }
                row->update(value);
            }
            if (relayout) resized();
        }
        void resized() override {
            viewport.setBounds(getLocalBounds());
            const int pitch = compactRow ? 25 : 32;
            const int height = int(rows.size()) * pitch;
            const int width = juce::jmax(0, getWidth() - (height > getHeight() ? viewport.getScrollBarThickness() : 0));
            content.setSize(width, height);
            int y = 0, order = 0;
            for (auto& [key, row] : rows) {
                row->setExplicitFocusOrder(++order);
                row->setBounds(0, y, width, pitch - 2);
                y += pitch;
            }
        }
        Row* find(const String& exe) const {
            const auto entry = rows.find(exe);
            return entry == rows.end() ? nullptr : entry->second.get();
        }
        void applyTheme() {
            for (auto& [key, row] : rows) row->repaint();
        }
        std::size_t size() const { return rows.size(); }
    private:
        AssignmentsView& owner;
        bool compactRow;
        Component content;
        juce::Viewport viewport;
        std::map<String, std::unique_ptr<Row>> rows;
    };

public:
    AssignmentsView(RuleSet& r, const ChannelLabels& l) : rules(r), labels(l) {
        setName("Applications");
        setTitle("Applications");
        heading.setText("Applications", juce::dontSendNotification);
        empty.setText("Play sound in an app to see it here.", juce::dontSendNotification);
        addAndMakeVisible(heading);
        addAndMakeVisible(empty);
        addAndMakeVisible(apps);
        addAndMakeVisible(disclosure);
        addChildComponent(fileName);
        addChildComponent(channel);
        addChildComponent(assign);
        addChildComponent(reason);
        heading.setTitle("Applications");
        disclosure.setClickingTogglesState(true);
        disclosure.onClick = [this] {
            for (auto* control : std::initializer_list<Component*>{&fileName, &channel, &assign})
                control->setVisible(disclosure.getToggleState());
            resized();
            if (onLayout) onLayout();
        };
        fileName.setComponentID("public-app-name");
        fileName.setName("addApp");
        fileName.setTitle("App file");
        fileName.setTextToShowWhenEmpty("App file name", tokens.textDim);
        channel.setComponentID("public-app-channel");
        channel.setName("addChannel");
        channel.setTitle("Channel");
        channel.setTextWhenNothingSelected("Choose a channel");
        for (int i = 0; i < ChannelLabels::count; ++i)
            if (takesApps(ChannelLabels::ids()[i])) channel.addItem(labels.label(i), i + 1);
        channel.setSelectedId(1, juce::dontSendNotification);
        assign.setComponentID("public-assign");
        assign.setName("Assign");
        assign.setTitle("Add app to channel");
        assign.onClick = [this] {
            moveApp(normalizeExe(fileName.getText()), channel.getSelectedId());
            if (reason.getText().isEmpty()) fileName.clear();
        };
        fileName.onReturnKey = assign.onClick;
        setTokens(tokens);
    }

    void attachStrip(int index, Component& strip) {
        auto list = std::make_unique<Rows>(*this, true);
        list->setTitle("Apps in " + labels.label(index));
        strip.addAndMakeVisible(*list);
        stripRows[size_t(index)] = std::move(list);
    }
    Component& appsInStrip(int index) { return *stripRows[size_t(index)]; }
    juce::Label& appHeading() { return heading; }
    int preferredHeight() const {
        return 174 + (disclosure.getToggleState() ? 38 : 0) + (reason.isVisible() ? 22 : 0);
    }
    void setTokens(const Tokens& t) {
        tokens = t;
        tokens.scale = 1.f;
        heading.setFont(tokens.bold(16.f));
        heading.setColour(juce::Label::textColourId, tokens.textMain);
        empty.setFont(tokens.ui(14.f));
        reason.setFont(tokens.ui(14.f));
        fileName.setFont(tokens.ui(14.f));
        empty.setColour(juce::Label::textColourId, tokens.textDim);
        reason.setColour(juce::Label::textColourId, tokens.textMain);
        fileName.setTextToShowWhenEmpty("App file name", tokens.textDim);
        apps.applyTheme();
        for (const auto& list : stripRows) if (list) list->applyTheme();
        repaint();
    }
    void setActivity(const ezmix::ActiveApps& playing) {
        std::map<String, RowData> appRows;
        std::array<std::map<String, RowData>, ChannelLabels::count> channels;
        for (const auto& [exe, activity] : playing) {
            auto& details = metadata[exe];
            if (details.name.isEmpty() || details.path != activity.path) {
                if (activity.path.isEmpty()) details = {activity.path, displayName(exe, {}), {}};
                else if (isLocalProgramPath(activity.path.toWideCharPointer()))
                    details = {activity.path, displayName(exe, fileDescription(activity.path)), icons.iconFor(activity.path)};
                else details = {activity.path, exe, {}};
            }
            appRows.emplace(exe, RowData{details.name, rules.channelOf(exe), details.icon, activity.peak, true});
        }
        for (const auto& rule : rules.list()) {
            const int i = ChannelLabels::ids().indexOf(rule.channel);
            if (i < 0 || !stripRows[size_t(i)]) continue;
            const auto live = appRows.find(rule.exe);
            const auto info = metadata.find(rule.exe);
            auto row = live != appRows.end() ? live->second
                : info != metadata.end() ? RowData{info->second.name, rule.channel, info->second.icon}
                                         : RowData{displayName(rule.exe, {}), rule.channel, {}};
            channels[size_t(i)].emplace(rule.exe, std::move(row));
        }
        apps.update(appRows);
        empty.setVisible(appRows.empty());
        for (size_t i = 0; i < stripRows.size(); ++i)
            if (stripRows[i]) stripRows[i]->update(channels[i]);
    }

    static bool acceptsDrop(const juce::var& details) {
        return details.isString() && details.toString().startsWith(dragPrefix);
    }
    void dropApp(const juce::var& details, int index) {
        if (acceptsDrop(details))
            moveApp(normalizeExe(details.toString().fromFirstOccurrenceOf(dragPrefix, false, false)), index + 1);
    }
    void paint(juce::Graphics& g) override {
        ui::paintStripSurface(g, getLocalBounds().toFloat(), tokens, tokens.channel(ui::Channel::browser));
    }
    void resized() override {
        auto area = getLocalBounds().reduced(12, 6);
        auto header = area.removeFromTop(30);
        disclosure.setBounds(header.removeFromRight(145).reduced(0, 2));
        heading.setBounds(header.removeFromLeft(132));
        if (reason.isVisible()) reason.setBounds(area.removeFromBottom(22));
        if (disclosure.getToggleState()) {
            area.removeFromBottom(6);
            auto form = area.removeFromBottom(32);
            assign.setBounds(form.removeFromRight(146));
            form.removeFromRight(8);
            channel.setBounds(form.removeFromRight(148));
            form.removeFromRight(8);
            fileName.setBounds(form.removeFromLeft(310));
        }
        apps.setBounds(area);
        empty.setBounds(area.removeFromTop(32));
    }
    std::function<void()> onRulesChanged, onLayout;

    static bool uiCheck() {
        const auto tmp = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("ezsound-assignments-ui-check", ".json");
        RuleSet rs(tmp);
        ChannelLabels labels(juce::File{});
        AssignmentsView view(rs, labels);
        Component game, music;
        const int gameIndex = ChannelLabels::ids().indexOf("game");
        const int musicIndex = ChannelLabels::ids().indexOf("music");
        view.attachStrip(gameIndex, game);
        view.attachStrip(musicIndex, music);

        ezmix::ActiveApps playing;
        ezmix::addActiveApp(playing, "ezsound.exe", {}, 1.f);
        ezmix::addActiveApp(playing, "ez-hardware-sidecar.exe", {}, 1.f);
        ezmix::addActiveApp(playing, "sample.exe", {}, .25f);
        ezmix::addActiveApp(playing, "sample.exe", {}, .75f);
        view.setActivity(playing);
        auto* row = view.apps.find("sample.exe");
        bool ok = view.apps.size() == 1 && row && row->data.name == "Sample" &&
            row->data.channel.isEmpty() && row->data.peak == .75f;
        view.dropApp("ezsound-app:sample.exe", gameIndex);
        ok = ok && RuleSet(tmp).channelOf("sample.exe") == "game";
        view.setActivity({});
        auto* idle = view.stripRows[size_t(gameIndex)]->find("sample.exe");
        ok = ok && view.apps.size() == 0 && idle && !idle->data.active;
        view.setActivity(playing);
        row = view.apps.find("sample.exe");
        auto* live = view.stripRows[size_t(gameIndex)]->find("sample.exe");
        ok = ok && row && row->data.channel == "game" && live && live->data.active;
        // A menu item selected by Enter and one selected by mouse both call this handler.
        if (row) view.applyMenuChoice(row->exe, musicIndex + 1);
        ok = ok && displayName("snippingtool.exe", "  ") == "Snippingtool" &&
            displayName("sample.EXE", "  Windows Name  ") == "Windows Name" &&
            displayName("sample.EXE", {}) == "Sample";
        RuleSet reloaded(tmp);
        AssignmentsView reopened(reloaded, labels);
        Component reopenedMusic;
        reopened.attachStrip(musicIndex, reopenedMusic);
        reopened.setActivity(playing);
        auto* restored = reopened.stripRows[size_t(musicIndex)]->find("sample.exe");
        ok = ok && reloaded.channelOf("sample.exe") == "music" && restored && restored->data.active &&
            restored->removeButton.getButtonText() == "X" &&
            restored->removeButton.getTooltip() == "Remove Sample from " + labels.label(musicIndex);
        reopened.applyMenuChoice("sample.exe", unassign);
        ok = ok && RuleSet(tmp).channelOf("sample.exe").isEmpty();
        tmp.deleteFile();
        return ok;
    }

private:
    struct Metadata { String path, name; juce::Image icon; };
    static String displayName(const String& exe, const String& description) {
        const auto name = description.trim();
        if (name.isNotEmpty()) return name;
        const auto stem = exe.endsWithIgnoreCase(".exe") ? exe.dropLastCharacters(4) : exe;
        return stem.substring(0, 1).toUpperCase() + stem.substring(1);
    }
    static String fileDescription(const String& path) {
        if (path.isEmpty()) return {};
        DWORD unused{};
        const auto size = GetFileVersionInfoSizeW(path.toWideCharPointer(), &unused);
        if (!size) return {};
        std::vector<char> buffer(size);
        if (!GetFileVersionInfoW(path.toWideCharPointer(), 0, size, buffer.data())) return {};
        struct Language { WORD language, codePage; };
        void* raw{};
        UINT bytes{};
        if (!VerQueryValueW(buffer.data(), L"\\VarFileInfo\\Translation", &raw, &bytes)) return {};
        const auto* languages = static_cast<const Language*>(raw);
        for (size_t i = 0; i < bytes / sizeof(Language); ++i) {
            wchar_t query[64]{};
            swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\FileDescription",
                       unsigned(languages[i].language), unsigned(languages[i].codePage));
            void* value{};
            UINT chars{};
            if (VerQueryValueW(buffer.data(), query, &value, &chars) && chars > 1) {
                const String description(static_cast<const wchar_t*>(value));
                if (description.trim().isNotEmpty()) return description;
            }
        }
        return {};
    }
    String channelLabel(const String& id) const {
        const int i = ChannelLabels::ids().indexOf(id);
        return i < 0 ? String("Not assigned") : labels.label(i);
    }
    void openMoveMenu(Row& row) {
        juce::PopupMenu menu;
        const auto current = rules.channelOf(row.exe);
        for (int i = 0; i < ChannelLabels::count; ++i) {
            const auto& id = ChannelLabels::ids()[i];
            if (takesApps(id)) menu.addItem(i + 1, labels.label(i), current != id, current == id);
        }
        menu.addSeparator();
        menu.addItem(unassign, "Not assigned", current.isNotEmpty(), current.isEmpty());
        const Component::SafePointer<AssignmentsView> safe(this);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&row),
                           [safe, exe = row.exe](int choice) {
                               if (safe) safe->applyMenuChoice(exe, choice);
                           });
    }
    void applyMenuChoice(const String& exe, int choice) {
        if (choice != 0) moveApp(exe, choice);
    }
    void moveApp(const String& exe, int choice) {
        String error;
        if (choice == unassign) {
            if (!rules.unassign(exe)) error = "Could not remove the assignment. Try again.";
        } else if (choice > 0 && choice <= ChannelLabels::count) {
            const auto& id = ChannelLabels::ids()[choice - 1];
            if (rules.channelOf(exe) != id) error = rules.assign(exe, id);
        } else {
            error = "Choose a channel.";
        }
        reason.setText(error, juce::dontSendNotification);
        reason.setVisible(error.isNotEmpty());
        if (onLayout) onLayout();
        if (error.isEmpty() && onRulesChanged) onRulesChanged();
    }

    RuleSet& rules;
    const ChannelLabels& labels;
    Tokens tokens = ez::themedTokens();
    ExeIconCache icons;
    std::map<String, Metadata> metadata;
    Rows apps{*this, false};
    std::array<std::unique_ptr<Rows>, ChannelLabels::count> stripRows;
    juce::Label heading{"Applications"}, empty, reason;
    juce::TextButton disclosure{"Add by file name"}, assign{"Add app to channel"};
    juce::TextEditor fileName;
    NamedComboBox channel;
};
} // namespace ez::apps
