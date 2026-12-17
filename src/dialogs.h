/*
 * VB Recorder - Windows audio recorder
 * Copyright (C) 2026 Vitor Bruski
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY. See the GNU General Public License for more details.
 *
 * A copy of the license comes with this program, in the LICENSE file. If not,
 * see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <functional>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "audio_engine.h"
#include "config.h"
#include "ui.h"
#include "updater.h"

class HotkeysDialog : public ui::Dialog {
public:
    explicit HotkeysDialog(ConfigManager& config);

protected:
    void OnInit() override;
    bool OnCommand(int id, int code, HWND control) override;

private:
    ConfigManager& config_;
    std::vector<std::pair<std::wstring, HWND>> ctrls_;
};

class SettingsDialog : public ui::Dialog {
public:
    /* check_update runs the "Check for update" button; it returns true when
       the program is about to be replaced by the new version, which closes
       the dialog. */
    SettingsDialog(ConfigManager& config, std::function<void()> on_keys_saved,
                   std::function<bool(HWND)> check_update);

    /* Typed buffer, or -1 if it is not a valid number in range. */
    int BufferValue() const;
    /* How often recordings are split into files, as typed (30:00); empty is never. */
    std::wstring split_text;
    std::wstring LanguageCode() const { return language_; }
    bool start_minimized = false;
    bool tray = false;
    bool on_top = true;
    bool multiple = false;  // more than one VB Recorder open at once
    bool check_updates = true;
    bool start_with_windows = false;
    bool countdown = false;
    int preroll = 0;  // seconds of pre-recording
    bool preroll_file = false;  // the pre-recording goes into a file of its own
    bool updating = false;  // closed because the update is being installed

protected:
    void OnInit() override;
    bool OnCommand(int id, int code, HWND control) override;
    bool OnCharHook(const MSG& msg) override;

private:
    void OnOk();

    ConfigManager& config_;
    std::function<void()> on_keys_saved_;
    std::function<bool(HWND)> check_update_;
    std::vector<std::wstring> codes_;
    std::wstring language_;
    std::wstring buffer_text_;
    HWND cmb_lang_ = nullptr, chk_start_min_ = nullptr, chk_tray_ = nullptr,
         chk_on_top_ = nullptr, txt_buffer_ = nullptr, btn_keys_ = nullptr, btn_ok_ = nullptr,
         btn_cancel_ = nullptr, chk_updates_ = nullptr, btn_check_ = nullptr,
         chk_startup_ = nullptr, chk_countdown_ = nullptr, txt_split_ = nullptr,
         txt_preroll_ = nullptr, chk_multiple_ = nullptr, chk_preroll_file_ = nullptr;
};

/* The tags of the recordings: a field for each, and after each a Variables
   button whose menu puts a variable ($name...) where the cursor is in it.
   Ok keeps them all, empty ones included: an empty field writes no tag. */
class TagsDialog : public ui::Dialog {
public:
    explicit TagsDialog(const TagValues& tags);
    TagValues result;

protected:
    void OnInit() override;
    bool OnCommand(int id, int code, HWND control) override;
    bool OnCharHook(const MSG& msg) override;

private:
    void ShowVariables(int field);

    TagValues tags_;
    HWND edit_[TAG_COUNT] = {};
    HWND vars_[TAG_COUNT] = {};
    HWND btn_ok_ = nullptr, btn_cancel_ = nullptr;
};

/* Renames the last recording: a field for each file, with its name without
   the extension, and one for its folder when it was recorded in a folder of
   its own (folder empty when not). The names are checked for what Windows
   does not accept in a file name. */
class RenameDialog : public ui::Dialog {
public:
    RenameDialog(const std::wstring& folder, const std::vector<std::wstring>& names);
    std::wstring folder_result;
    std::vector<std::wstring> result;

protected:
    void OnInit() override;
    bool OnCommand(int id, int code, HWND control) override;

private:
    std::wstring folder_;
    std::vector<std::wstring> names_;
    HWND folder_edit_ = nullptr;
    std::vector<HWND> edits_;
};

/* Removes a source, from the tray: a plain list of the sources, without
   check boxes; ShowModal gives IDOK with `result` the one chosen. */
class RemoveSourceDialog : public ui::Dialog {
public:
    explicit RemoveSourceDialog(const std::vector<std::wstring>& names);
    std::vector<int> result;  // the sources selected, in order

protected:
    void OnInit() override;
    bool OnCommand(int id, int code, HWND control) override;

private:
    std::vector<std::wstring> names_;
    HWND list_ = nullptr;
};

/* Offers an update, with what is new in it. The notes come first, where the
   focus starts, and Enter does nothing in them, so reading them never says
   yes by accident; Esc says no. ShowModal gives IDOK for yes. */
class UpdateDialog : public ui::Dialog {
public:
    explicit UpdateDialog(const UpdateInfo& info);

protected:
    void OnInit() override;
    bool OnCommand(int id, int code, HWND control) override;
    bool OnCharHook(const MSG& msg) override;

private:
    UpdateInfo info_;
    HWND notes_ = nullptr;
};

/* Downloads an update, with a progress bar and a Cancel button. */
class DownloadDialog : public ui::Dialog {
public:
    DownloadDialog(const UpdateInfo& info, const std::wstring& file);
    ~DownloadDialog();
    bool ok = false;         // downloaded
    bool cancelled = false;  // the user gave up

protected:
    void OnInit() override;
    bool OnCommand(int id, int code, HWND control) override;
    INT_PTR OnMessage(UINT msg, WPARAM wp, LPARAM lp, bool* handled) override;

private:
    static DWORD WINAPI Worker(void* self);
    UpdateInfo info_;
    std::wstring file_;
    std::atomic<bool> cancel_{false};
    HANDLE thread_ = nullptr;
    HWND bar_ = nullptr;
};

class AddSourceDialog : public ui::Dialog {
public:
    /* output_format returns the sample rate and channels of the main window,
       so the test sounds like the recording. */
    AddSourceDialog(AudioEngine& audio, const std::vector<Source>& existing,
                    const Source* edit_source, std::function<std::pair<int, int>()> output_format);

    bool has_selected = false;
    Source selected;

protected:
    void OnInit() override;
    bool OnCommand(int id, int code, HWND control) override;
    bool OnCharHook(const MSG& msg) override;
    INT_PTR OnMessage(UINT msg, WPARAM wp, LPARAM lp, bool* handled) override;

private:
    typedef std::tuple<std::wstring, int, std::wstring> SourceItem;  // type, id, name

    void PopulateFilter(int sel);
    void OnFilterChange();
    std::set<std::pair<std::wstring, int>> ExistingIds() const;
    void LoadProcesses();
    void OnRefresh();
    void OnBrowseExe();
    void OnBrowseBackground(bool folder);
    void OnBrowseSoundFont();
    /* The soundfont typed, without the quotes of "Copy as path". */
    std::wstring SoundFontPath() const;
    std::wstring BackgroundPath() const;
    void OnBrowsePlaylist();
    /* The stream URL typed, or the path of a playlist, without quotes. */
    std::wstring StreamUrl() const;
    void UpdateFolderOptions();
    int SelectedDevice() const;  // -1 if the source is not a device
    int CheckedFilter() const;
    void UpdateOkState();
    void UpdateTestState();
    void OnTest();
    void StopTest();
    void Preview(const FxSettings& fx);
    void OnEqualizer();
    void OnEffects();
    void OnNoise();
    void OnSidechain();
    double Volume() const;
    void UpdateDbLabel();
    INT_PTR OnUrlTestDone(int error);
    double Pan() const;  // -1 left, 0 center, +1 right
    void UpdatePanLabel();
    void UpdateXfadeValue(int i);
    void OnOk();
    static LRESULT CALLBACK SliderProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

    AudioEngine& audio_;
    std::vector<Source> existing_;
    bool editing_ = false;
    Source edit_source_;
    FxSettings fx_;
    std::function<std::pair<int, int>()> output_format_;
    bool testing_ = false;
    int filter_ = 0;
    std::vector<SourceItem> device_items_, process_items_;
    std::vector<SourceItem> exe_items_;  // always empty: the name is typed
    const std::vector<SourceItem>* current_items_ = nullptr;
    HWND rb_exe_ = nullptr, lbl_src_ = nullptr, lbl_exe_ = nullptr, txt_exe_ = nullptr;
    HWND rb_file_ = nullptr, lbl_file_ = nullptr, txt_file_ = nullptr, btn_file_browse_ = nullptr,
         btn_folder_browse_ = nullptr, lbl_soundfont_ = nullptr, txt_soundfont_ = nullptr,
         btn_soundfont_browse_ = nullptr, chk_preload_ = nullptr, chk_loop_ = nullptr, chk_shuffle_ = nullptr,
         chk_subfolders_ = nullptr, chk_listen_ = nullptr;
    // The delay of the source, and the crossfade of a background audio.
    HWND lbl_delay_ = nullptr, txt_delay_ = nullptr, spin_delay_ = nullptr;
    HWND lbl_xfade_[3] = {}, sld_xfade_[3] = {};
    HWND rb_url_ = nullptr, lbl_url_ = nullptr, txt_url_ = nullptr, btn_url_browse_ = nullptr;
    HWND lbl_pick_ = nullptr, cmb_pick_ = nullptr;  // the channels recorded
    HWND grp_ = nullptr, rb_devices_ = nullptr, rb_processes_ = nullptr, cmb_ = nullptr,
         sld_ = nullptr, sld_pan_ = nullptr, btn_test_ = nullptr, btn_refresh_ = nullptr, btn_eq_ = nullptr, btn_fx_ = nullptr, chk_all_ = nullptr, chk_stereo_ = nullptr, btn_exe_browse_ = nullptr,
         btn_noise_ = nullptr, btn_sidechain_ = nullptr, btn_ok_ = nullptr,
         btn_cancel_ = nullptr, note_ = nullptr;
};

/* The list of scheduled recordings: add, edit and remove; Ok keeps the
   changes. */
class ScheduleListDialog : public ui::Dialog {
public:
    explicit ScheduleListDialog(const std::vector<Schedule>& schedules);
    std::vector<Schedule> result;

protected:
    void OnInit() override;
    bool OnCommand(int id, int code, HWND control) override;
    bool OnCharHook(const MSG& msg) override;

private:
    void Refresh(int select);
    int Selected() const;
    void OnAdd();
    void OnEdit();
    void OnRemove();

    std::vector<Schedule> list_;
    HWND lst_ = nullptr, btn_edit_ = nullptr, btn_remove_ = nullptr;
};

/* One scheduled recording: date, time and whether it leaves the list. */
class ScheduleDialog : public ui::Dialog {
public:
    ScheduleDialog(const Schedule* edit);
    Schedule result;

protected:
    void OnInit() override;
    bool OnCommand(int id, int code, HWND control) override;

private:
    void OnOk();

    bool editing_;
    HWND txt_date_ = nullptr, txt_time_ = nullptr, txt_duration_ = nullptr, chk_remove_ = nullptr;
};

/* Single-choice list (wx.SingleChoiceDialog). Returns the index, or -1. */
int SingleChoice(HWND parent, const std::wstring& message, const std::wstring& title,
                 const std::vector<std::wstring>& items, bool on_top);

/* Folder picker. Returns false if the user cancels. */
bool PickFolder(HWND parent, const std::wstring& title, std::wstring* path);

/* Picker for one existing file, showing only those that match pattern
   ("*.exe"), under the name kind. Returns false if the user cancels. */
bool PickFile(HWND parent, const std::wstring& title, const std::wstring& kind,
              const std::wstring& pattern, std::wstring* path);

/* Native Yes/No question: warning icon (with the Windows sound) and focus on
   Yes. The question icon is not used because the SystemQuestion sound has no
   assigned sound on Windows 10/11 and the box would be silent.
   MB_SETFOREGROUND brings it to the front when called from the tray menu. */
bool ConfirmYesNo(HWND parent, const std::wstring& message, const std::wstring& title);
