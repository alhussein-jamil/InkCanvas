#include "../notes_workspace.hpp"

#include <fstream>

namespace inkcanvas {

std::vector<std::string> NotesWorkspace::allFolderNames() const {
    std::vector<std::string> names;
    names.reserve(ui.folderCards.size());
    for (const auto& f : ui.folderCards) names.push_back(f.name);
    return names;
}

bool NotesWorkspace::moveNotesToFolder(const std::unordered_set<std::string>& ids, const std::string& dest) {
    size_t failed = 0;
    size_t moved = 0;
    std::error_code ec;
    for (const auto& id : ids) {
        const std::string path = data + "/" + id + ".folder";
        if (dest.empty()) {
            ec.clear();
            std::filesystem::remove(path, ec);
            if (ec && ec != std::errc::no_such_file_or_directory) ++failed;
            else ++moved;
        } else if (!Storage::writeTextAtomic(path, dest)) {
            ++failed;
        } else {
            ++moved;
        }
    }
    if (failed) {
        ui.hint = "Could not move " + std::to_string(failed) +
                  (failed == 1 ? " note." : " notes.");
    } else {
        ui.hint = "Moved " + std::to_string(moved) +
                  (moved == 1 ? " note" : " notes") +
                  (dest.empty() ? " to Home" : (" to " + dest));
    }
    expire = lastInput + 2200;
    return failed == 0;
}

void NotesWorkspace::listNotes() {
    std::vector<NoteLibrary::FolderInfo> folders;
    if (!library.scan(data, folders)) ui.hint = "Some notes could not be listed.";
    ui.librarySize = library.size();
    ui.resumeId = current;
    if (current.empty()) Storage::readFile(data + "/last-board", ui.resumeId, 256);
    if (!library.contains(ui.resumeId)) ui.resumeId.clear();
    if (!ui.resumeId.empty()) {
        ui.resumeTitle = NoteLibrary::title(data, ui.resumeId);
        std::string folder;
        if (Storage::readFile(data + "/" + ui.resumeId + ".folder", folder, 48) && !folder.empty())
            ui.resumeTitle = folder + " / " + ui.resumeTitle;
        uint32_t header[4];
        std::ifstream input(data + "/" + ui.resumeId + ".indb", std::ios::binary);
        if (input.read(reinterpret_cast<char*>(header), sizeof header) &&
            header[0] == Storage::kDocumentMagic && header[1] == Storage::kDocumentVersion &&
            header[2] > 1 && header[2] <= 512 && header[3] < header[2])
            ui.resumeTitle += "    " + std::to_string(readPosition(data + "/" + ui.resumeId, header[2], header[3])+1) + "/" + std::to_string(header[2]);
    }
    ui.folderCards.clear();
    ui.folderCards.reserve(folders.size());
    bool currentFolderExists = ui.currentFolder.empty();
    for (auto& f : folders) {
        if (f.name == ui.currentFolder) currentFolderExists = true;
        ui.folderCards.push_back({std::move(f.name), f.count});
    }
    if (!currentFolderExists) ui.currentFolder.clear();
    ui.folderPage = std::clamp(ui.folderPage, 0, std::max(0, ui.folderPageCount() - 1));
    filterNotes(current);
}

void NotesWorkspace::filterNotes(const std::string& focus) {
    ui.notes.clear();
    ui.page = 0;
    thumbnailPage = -1;
    library.filter(ui.globalSearch && !ui.search.empty() ? "" : ui.currentFolder, ui.search, ui.alphabetic,
                   [&](const auto& id, const auto& title, const auto& folder) {
                       if (id == focus) ui.page = int(ui.notes.size()) / Controls::notesPageSize;
                       ui.notes.push_back({id, title, folder, {}});
                   });
    loadVisibleThumbnails();
}

void NotesWorkspace::changePage(int target) {
    ui.page = std::clamp(target, 0, std::max(0, ui.pageCountForScreen()-1));
    if (atHome() && ui.screen == Controls::Screen::Library) loadVisibleThumbnails();
}

void NotesWorkspace::loadVisibleThumbnails() {
    constexpr int count = Controls::notesPageSize;
    if (thumbnailPage == ui.page) return;
    if (thumbnailPage >= 0)
        for (int i = thumbnailPage*count; i < (thumbnailPage+1)*count && i < int(ui.notes.size()); ++i)
            ui.notes[i].thumb.reset();
    thumbnailPage = ui.page;
    for (int i = ui.page*count; i < (ui.page+1)*count && i < int(ui.notes.size()); ++i) {
        auto& row = ui.notes[i];
        row.thumb = Storage::loadThumbnail(data + "/" + row.id + ".thumb");
    }
}

std::filesystem::path NotesWorkspace::storageRootPath() const {
    namespace fs = std::filesystem;
    fs::path home = fs::path(data).lexically_normal();
    if (home.filename() == "InkCanvas" && home.has_parent_path()) {
        std::error_code ec;
        if (fs::is_directory(home.parent_path(), ec)) return home.parent_path();
    }
    return home;
}

static bool pathInsideRoot(const std::filesystem::path& p, const std::filesystem::path& root) {
    auto pit = p.begin(), rit = root.begin();
    for (; rit != root.end(); ++rit, ++pit) {
        if (pit == p.end() || *pit != *rit) return false;
    }
    return true;
}

static std::string labelForFolder(const std::filesystem::path& dir, const std::string& dataDir,
                                  const std::filesystem::path& root) {
    if (dir == std::filesystem::path(dataDir).lexically_normal()) return "InkCanvas";
    if (dir == root) return "Storage";
    if (dir.filename() == "InkCanvas" && dir.parent_path().filename() == "Dropbox PocketBook")
        return "Dropbox";
    if (dir.filename() == "Dropbox PocketBook") return "Dropbox";
    if (dir.filename() == "My pictures") return "Pictures";
    return dir.filename().string();
}

void NotesWorkspace::openFileBrowser(bool pickFolder, const std::string& initialDir) {
    namespace fs = std::filesystem;
    const fs::path home = fs::path(data).lexically_normal();
    const fs::path root = storageRootPath().lexically_normal();
    std::error_code ec;
    fs::create_directories(home / "Images", ec);

    ui.browserPickFolder = pickFolder;
    ui.browserRoot = root.string();
    ui.browserPlaces.clear();

    auto addPlace = [&](const std::string& label, const fs::path& path) {
        if (ui.browserPlaces.size() >= 5) return;
        std::error_code err;
        if (fs::is_directory(path, err))
            ui.browserPlaces.push_back({label, path.lexically_normal().string()});
    };

    if (root != home) {
        addPlace("Storage", root);
        addPlace("Images", home / "Images");
        addPlace("Photo", root / "Photo");
        addPlace("Dropbox", root / "Dropbox PocketBook");
        addPlace("Downloads", root / "Downloads");
        addPlace("Pictures", root / "My pictures");
    } else {
        addPlace("Home", home);
        addPlace("Images", home / "Images");
    }

    fs::path start;
    if (!initialDir.empty()) {
        fs::path cand = fs::path(initialDir).lexically_normal();
        if (fs::is_directory(cand, ec) && pathInsideRoot(cand, root)) start = cand;
    }
    if (start.empty()) {
        if (pickFolder) {
            start = root;
        } else {
            bool imagesHasFile = false;
            for (fs::directory_iterator it(home / "Images", ec), end; !ec && it != end; it.increment(ec)) {
                if (classifyImport(it->path().native()) != ImportKind::Unknown) {
                    imagesHasFile = true;
                    break;
                }
            }
            if (imagesHasFile) start = home / "Images";
            else if (root != home && fs::is_directory(root / "Photo", ec)) start = root / "Photo";
            else start = home;
        }
    }

    ui.panel = Controls::Panel::Menu;
    ui.screen = Controls::Screen::Browser;
    scanBrowserDir(start.string());
}

void NotesWorkspace::scanBrowserDir(const std::string& dir) {
    namespace fs = std::filesystem;
    const fs::path root = fs::path(ui.browserRoot).lexically_normal();
    fs::path cur = fs::path(dir).lexically_normal();
    if (!pathInsideRoot(cur, root)) cur = root;
    std::error_code ec;
    if (!fs::is_directory(cur, ec)) cur = root;

    ui.browserDir = cur.string();
    ui.page = 0;

    std::string crumb = (root == fs::path(data).lexically_normal()) ? "Home" : "Storage";
    if (cur != root) {
        fs::path rel = cur.lexically_relative(root);
        for (const auto& part : rel) {
            std::string seg = part.string();
            if (!seg.empty() && seg != ".") crumb += " / " + seg;
        }
    }
    ui.browserBreadcrumb = crumb;

    std::vector<Controls::FileRow> dirs;
    std::vector<Controls::FileRow> regular;
    const bool atRoot = (cur == root);
    for (fs::directory_iterator it(cur, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        const std::string fname = p.filename().string();
        if (fname.empty() || fname[0] == '.') continue;
        std::error_code stEc;
        if (it->is_directory(stEc)) {
            if (atRoot && (fname == "system" || fname == "System Volume Information")) continue;
            dirs.push_back({fname, p.lexically_normal().string(), true, 0});
        } else if (!ui.browserPickFolder && it->is_regular_file(stEc)) {
            if (classifyImport(p.native()) == ImportKind::Unknown) continue;
            uint64_t sz = it->file_size(stEc);
            if (stEc) sz = 0;
            regular.push_back({fname, p.lexically_normal().string(), false, sz});
        }
    }
    auto byFolded = [](const Controls::FileRow& a, const Controls::FileRow& b) {
        return NoteLibrary::fold(a.name) < NoteLibrary::fold(b.name);
    };
    std::sort(dirs.begin(), dirs.end(), byFolded);
    std::sort(regular.begin(), regular.end(), byFolded);
    ui.files = std::move(dirs);
    ui.files.insert(ui.files.end(), regular.begin(), regular.end());
}

void NotesWorkspace::browseTrash() {
    ui.screen = Controls::Screen::Trash;
    trashed = Trash::list(data);
    ui.trashCount = trashed.size();
    if (trashed.empty()) return;
    ui.trashIndex = std::min(ui.trashIndex, trashed.size() - 1);
    const auto& id = trashed[ui.trashIndex];
    if (!Storage::readFile(data + "/.trash/" + id + ".title", ui.trashTitle, 256))
        ui.trashTitle = id.substr(id.find('-') + 1);
    ui.trashBytes = Trash::bytes(data, id);
}

bool NotesWorkspace::homeAction(int action) {
    using C = Controls;
    using S = C::Screen;
    ui.hint.clear();
    expire = 0;
    switch (action) {
    case C::ContinueNote:
        if (current == ui.resumeId || switchBoard(ui.resumeId, false)) ui.panel = C::Panel::None;
        break;
    case C::SearchScope:
        ui.globalSearch = !ui.globalSearch;
        filterNotes();
        break;
    case C::ShowTrash:
        ui.trashIndex = 0;
        browseTrash();
        break;
    case C::PurgeNote: ui.screen = S::Purge; break;
    case C::ConfirmPurge:
        if (ui.screen == S::Purge && ui.trashIndex < trashed.size()) {
            if (!Storage::deleteNotebook(data + "/.trash", trashed[ui.trashIndex]))
                ui.hint = "Could not delete note.";
            browseTrash();
        }
        break;
    case C::RestoreNote:
        if (ui.screen == S::Trash && ui.trashIndex < trashed.size()) {
            if (Trash::restore(data, trashed[ui.trashIndex], unusedName())) {
                ui.screen = S::Library;
                ui.currentFolder.clear();
                ui.search.clear();
                listNotes();
                ui.hint = "Note restored";
                expire = lastInput + 2200;
            } else ui.hint = "Could not restore note.";
        }
        break;
    case C::DismissHint: break;
    case art::Menu:
        if (!current.empty()) ui.panel = C::Panel::None;
        break;
    case C::ExitHome: exitApp(); return true;
    case C::WelcomeDone:
        if (!Storage::writeTextAtomic(data+"/welcomed", "1")) ui.hint = "Could not save guide preference.";
        ui.screen = S::Library;
        listNotes();
        break;
    case C::RetrySave:
        if (forceSave()) {
            ui.panel = C::Panel::None;
            ui.hint = "Saved";
            expire = lastInput + 2000;
        }
        break;
    case C::RescueCopy: {
        auto name = unusedName();
        if (!name.empty() && withDocument([&](auto& doc) {
                return Storage::saveDocument(data + "/" + name + ".indb", doc);
            })) {
            current = name;
            saved = true;
            canvas.dirty_flag = document.dirty = false;
            saveDeadline = 0;
            Storage::writeTextAtomic(data + "/last-board", current);
            ui.panel = C::Panel::None;
            ui.hint = "Saved as " + name;
            expire = lastInput + 2600;
        } else ui.hint = "Could not save a copy.";
        break;
    }
    case C::Back:
        if (ui.screen == S::Working) { fileJob.requestCancel(); break; }
        if (ui.screen == S::SaveError) {
            ui.panel = C::Panel::None;
            ui.hint = "Unsaved changes";
            break;
        }
        if (ui.screen == S::Purge) ui.screen = S::Trash;
        else if (ui.screen == S::Trash) ui.screen = S::Settings;
        else if (ui.screen == S::MoveFolder) {
            ui.screen = S::Library;
            changePage(savedNotePage_);
        } else if (ui.screen == S::Delete) {
            ui.deletingNote.clear();
            ui.deletingFolders = false;
            ui.deletingFolderNoteCount = 0;
            ui.canDeleteFolderContents = false;
            ui.screen = S::Library;
        } else if (ui.screen == S::Library && ui.selecting) {
            clearSelection();
        } else if (ui.screen == S::Library && !ui.currentFolder.empty()) {
            ui.search.clear();
            ui.currentFolder.clear();
            filterNotes(current);
        } else if (ui.screen == S::Browser) {
            if (ui.browserPickFolder) {
                ui.screen = S::Confirm;
            } else {
                ui.panel = C::Panel::None;
                ui.screen = S::Library;
            }
        } else if (ui.screen == S::Confirm) ui.screen = S::Format;
        else if (ui.screen == S::Format) {
            if (ui.shareFromHome) {
                ui.shareFromHome = false;
                ui.screen = S::Library;
            } else {
                ui.panel = C::Panel::None;
            }
        }
        else if (ui.screen == S::Library || ui.screen == S::Welcome) {
            if (current.empty()) exitApp();
            else ui.panel = C::Panel::None;
        } else {
            ui.screen = S::Library;
        }
        break;
    case C::ExitFolder:
        clearSelection();
        ui.search.clear();
        ui.currentFolder.clear();
        filterNotes(current);
        break;
    case C::FolderPrev:
    case C::FolderNext:
        ui.folderPage = std::clamp(ui.folderPage + (action == C::FolderPrev ? -1 : 1),
                                   0, std::max(0, ui.folderPageCount() - 1));
        break;
    case C::NewFolder:
        if (!askText(PromptNewFolder, "New folder", "", 48))
            ui.hint = "Keyboard unavailable.";
        break;
    case C::RenameFolder: {
        std::string target;
        if (ui.selecting && ui.selectingFolders && ui.selectedIds.size() == 1)
            target = *ui.selectedIds.begin();
        else if (!ui.currentFolder.empty())
            target = ui.currentFolder;
        else
            break;
        renameFolderTarget_ = target;
        if (!askText(PromptRenameFolder, "Rename folder", renameFolderTarget_, 48)) {
            renameFolderTarget_.clear();
            ui.hint = "Keyboard unavailable.";
        }
        break;
    }
    case C::MoveSelected:
        if (ui.screen == S::Actions && ui.menuIndex < ui.notes.size()) {
            ui.selecting = true;
            ui.selectedIds = {ui.notes[ui.menuIndex].id};
        }
        if (ui.selecting && !ui.selectingFolders && !ui.selectedIds.empty()) {
            ui.pickerFolders.clear();
            for (const auto& f : ui.folderCards)
                if (f.name != ui.currentFolder) ui.pickerFolders.push_back(f.name);
            savedNotePage_ = ui.page;
            ui.page = 0;
            ui.screen = S::MoveFolder;
        }
        break;
    case C::MoveToRoot:
        if (ui.screen == S::MoveFolder && !ui.selectedIds.empty()) {
            bool ok = moveNotesToFolder(ui.selectedIds, "");
            clearSelection();
            ui.screen = S::Library;
            ui.currentFolder.clear();
            listNotes();
            if (ok) {
                ui.hint = "Moved to Home";
                expire = lastInput + 2200;
            }
        }
        break;
    case C::DeleteSelected:
        if (ui.selectingFolders && !ui.selectedIds.empty()) {
            ui.deletingNote.clear();
            ui.deletingFolderNoteCount = library.notesInFolders(ui.selectedIds).size();
            ui.canDeleteFolderContents = (ui.librarySize > ui.deletingFolderNoteCount);
            ui.deletingFolders = true;
            ui.screen = S::Delete;
        } else if (!ui.selectingFolders && !ui.selectedIds.empty() &&
                   ui.selectedIds.size() < ui.librarySize) {
            ui.deletingNote.clear();
            ui.deletingFolders = false;
            ui.deletingFolderNoteCount = 0;
            ui.screen = S::Delete;
        }
        break;
    case C::ConfirmDeleteKeepNotes:
        if (ui.screen == S::Delete && ui.deletingFolders && !ui.selectedIds.empty()) {
            const size_t folderCount = ui.selectedIds.size();
            const size_t noteCount = ui.deletingFolderNoteCount;
            auto ids = library.notesInFolders(ui.selectedIds);
            size_t failures = 0;
            for (const auto& id : ids) {
                std::error_code ec;
                std::filesystem::remove(data + "/" + id + ".folder", ec);
                if (ec) ++failures;
            }
            std::vector<std::string> remaining;
            for (auto& name : allFolderNames())
                if (!ui.selectedIds.contains(name)) remaining.push_back(std::move(name));
            bool savedOk = !failures && Storage::saveFolders(data, remaining);
            if (ui.selectedIds.contains(ui.currentFolder)) ui.currentFolder.clear();
            clearSelection();
            ui.deletingFolders = false;
            ui.deletingFolderNoteCount = 0;
            ui.canDeleteFolderContents = false;
            ui.screen = S::Library;
            listNotes();
            if (failures) {
                ui.hint = "Could not move " + std::to_string(failures) + " to Home. Folders kept.";
            } else if (!savedOk) {
                ui.hint = "Could not update folders.";
            } else {
                ui.hint = folderCount > 1
                    ? (noteCount > 0 ? "Deleted folders (notes kept)" : "Deleted folders")
                    : (noteCount > 0 ? "Deleted folder (notes kept)" : "Deleted folder");
            }
            expire = lastInput + 2200;
        }
        break;
    case C::ConfirmDeleteWithNotes:
        if (ui.screen == S::Delete && ui.deletingFolders && !ui.selectedIds.empty() &&
            ui.canDeleteFolderContents) {
            const size_t folderCount = ui.selectedIds.size();
            auto ids = library.notesInFolders(ui.selectedIds);
            if (ids.size() >= ui.librarySize) {
                ui.hint = "Cannot delete all notes.";
                expire = lastInput + 2200;
                break;
            }
            saver.flush();
            bool deletedCurrent = false;
            size_t failed = 0;
            std::unordered_set<std::string> failedFolders;
            for (const auto& folder : ui.selectedIds) {
                for (const auto& id : library.notesInFolder(folder)) {
                    if (!Trash::put(data, id)) {
                        ++failed;
                        failedFolders.insert(folder);
                    } else if (id == current) {
                        deletedCurrent = true;
                    }
                }
            }
            std::vector<std::string> remaining;
            for (auto& name : allFolderNames()) {
                if (!ui.selectedIds.contains(name) || failedFolders.contains(name))
                    remaining.push_back(std::move(name));
            }
            bool savedOk = Storage::saveFolders(data, remaining);
            if (ui.selectedIds.contains(ui.currentFolder) && !failedFolders.contains(ui.currentFolder))
                ui.currentFolder.clear();
            if (deletedCurrent) openNextValidNote();
            clearSelection();
            ui.deletingFolders = false;
            ui.deletingFolderNoteCount = 0;
            ui.canDeleteFolderContents = false;
            ui.screen = S::Library;
            listNotes();
            if (failed)
                ui.hint = "Could not delete some notes.";
            else if (!savedOk)
                ui.hint = "Could not update folders.";
            else
                ui.hint = folderCount > 1 ? "Deleted folders and notes" : "Deleted folder and notes";
            expire = lastInput + 2200;
        }
        break;
    case C::Preferences: ui.screen = S::Settings; break;
    case C::ShowGuide: ui.screen = S::Welcome; break;
    case C::ThemePaper:
    case C::ThemeInk:
        ui.inkTheme = action == C::ThemeInk;
        if (!Storage::writeTextAtomic(data+"/home-theme", ui.inkTheme ? "1" : "0"))
            ui.hint = "Could not save theme.";
        break;
    case C::SortNotes:
        ui.alphabetic = !ui.alphabetic;
        if (!Storage::writeTextAtomic(data + "/alphabetic", ui.alphabetic ? "1" : "0"))
            ui.hint = "Could not save sort order.";
        else
            ui.hint = ui.alphabetic ? "Sorted A to Z" : "Sorted by recent";
        expire = lastInput + 2200;
        filterNotes(current);
        break;
    case C::SearchNotes:
        ui.globalSearch = false;
        if (!ui.search.empty()) {
            ui.search.clear();
            filterNotes(current);
        } else if (!askText(PromptSearch, "Search note titles", "", 48))
            ui.hint = "Keyboard unavailable.";
        break;
    case C::ConfirmDelete:
        if (ui.screen == S::Delete) {
            if (!ui.deletingNote.empty() && ui.librarySize > 1) {
                auto id = std::move(ui.deletingNote);
                ui.deletingNote.clear();
                saver.flush();
                if (!Trash::put(data, id)) ui.hint = "Could not delete note.";
                else if (id == current) openNextValidNote();
                clearSelection();
                ui.deletingFolders = false;
                ui.deletingFolderNoteCount = 0;
                ui.screen = S::Library;
                listNotes();
            } else if (!ui.deletingFolders && ui.selecting && !ui.selectingFolders &&
                       !ui.selectedIds.empty() && ui.selectedIds.size() < ui.librarySize) {
                saver.flush();
                bool deletedCurrent = false;
                size_t failed = 0;
                for (const auto& id : ui.selectedIds) {
                    if (!Trash::put(data, id)) ++failed;
                    else if (id == current) deletedCurrent = true;
                }
                if (deletedCurrent) openNextValidNote();
                clearSelection();
                ui.deletingNote.clear();
                ui.deletingFolders = false;
                ui.deletingFolderNoteCount = 0;
                ui.screen = S::Library;
                listNotes();
                if (failed) {
                    ui.hint = "Could not delete some notes.";
                    expire = lastInput + 2200;
                }
            }
        }
        break;
    case C::Previous:
    case C::Next:
        if (ui.screen == S::Trash) {
            if (action == C::Previous && ui.trashIndex) --ui.trashIndex;
            if (action == C::Next) ++ui.trashIndex;
            browseTrash();
            break;
        }
        changePage(ui.page + (action == C::Previous ? -1 : 1));
        break;
    case C::New:
        clearSelection();
        if (switchBoard(unusedName(), true)) {
            if (!ui.currentFolder.empty() &&
                !Storage::writeTextAtomic(data + "/" + current + ".folder", ui.currentFolder)) {
                ui.hint = "Created note, but could not assign folder.";
                expire = lastInput + 2200;
            }
            ui.panel = C::Panel::None;
            ui.screen = S::Library;
        }
        break;
    case C::PDFRange:
        if (!askText(PromptPDFRange, "Page or range", std::to_string(ui.pdfFirst) + "-" +
                     std::to_string(ui.pdfLast), 12)) ui.hint = "Keyboard unavailable.";
        break;
    case C::AsSVG: case C::AsPNG: case C::AsPDF: case C::AsNotebook:
        chooseExport(action);
        break;
    case C::ShareNote:
        if (ui.menuIndex < ui.notes.size()) {
            const std::string id = ui.notes[ui.menuIndex].id;
            if (current != id && !switchBoard(id, false)) break;
            if (!forceSave()) break;
            ui.shareFromHome = true;
            ui.screen = S::Format;
        }
        break;
    case C::BrowserUp:
        if (ui.screen == S::Browser && ui.browserDir != ui.browserRoot) {
            std::filesystem::path parent = std::filesystem::path(ui.browserDir).parent_path();
            scanBrowserDir(parent.string());
        }
        break;
    case C::BrowserChooseDir:
        if (ui.screen == S::Browser && ui.browserPickFolder) {
            ui.exportDir = ui.browserDir;
            ui.exportDirLabel = labelForFolder(ui.exportDir, data, storageRootPath());
            updateExportPath();
            ui.screen = S::Confirm;
        }
        break;
    case C::ExportPickFolder:
        openFileBrowser(true, ui.exportDir);
        break;
    case C::ExportRename: {
        std::string stem = std::filesystem::path(ui.exportName).stem().string();
        if (!askText(PromptExportName, "File name", stem, 64))
            ui.hint = "Keyboard unavailable.";
        break;
    }
    case C::WriteExport: exportCopy(); break;
    default:
        if (ui.screen == S::Browser && action >= C::BrowserPlace && action < C::BrowserPlace + 6) {
            int idx = action - C::BrowserPlace;
            if (idx >= 0 && idx < int(ui.browserPlaces.size()))
                scanBrowserDir(ui.browserPlaces[idx].path);
            break;
        }
        if (ui.screen == S::Browser && action >= C::File && action < C::File + C::browserPageSize) {
            size_t idx = size_t(ui.page * C::browserPageSize + (action - C::File));
            if (idx < ui.files.size()) {
                const auto entry = ui.files[idx];
                if (entry.isDir) {
                    scanBrowserDir(entry.path);
                    break;
                }
                if (!ui.browserPickFolder) {
                    openImportFile(entry.path, entry.name);
                    return true;
                }
            }
            break;
        }
        if (ui.screen == S::Confirm && action >= C::ShareTarget && action < C::ShareTarget + 4) {
            int idx = action - C::ShareTarget;
            if (idx >= 0 && idx < int(ui.shareTargets.size())) {
                ui.exportDir = ui.shareTargets[idx].path;
                ui.exportDirLabel = ui.shareTargets[idx].label;
                updateExportPath();
            }
            break;
        }
        if (ui.screen == S::MoveFolder && action >= C::FolderPickRow && action < C::Note) {
            int idx = ui.page * C::pageSize + (action - C::FolderPickRow);
            if (idx >= 0 && idx < int(ui.pickerFolders.size()) && !ui.selectedIds.empty()) {
                std::string folder = ui.pickerFolders[idx];
                bool ok = moveNotesToFolder(ui.selectedIds, folder);
                clearSelection();
                ui.screen = S::Library;
                listNotes();
                if (ok) {
                    ui.hint = "Moved to " + folder;
                    expire = lastInput + 2200;
                }
            }
            break;
        }
        if (ui.screen == S::Library && action >= C::FolderCard && action < C::FolderPickRow) {
            int idx = ui.folderPage * C::folderPageSize + action - C::FolderCard;
            if (idx >= 0 && idx < int(ui.folderCards.size())) {
                if (ui.selecting && ui.selectingFolders) {
                    const auto& name = ui.folderCards[idx].name;
                    if (!ui.selectedIds.erase(name)) ui.selectedIds.insert(name);
                    if (ui.selectedIds.empty()) clearSelection();
                } else if (!ui.selecting) {
                    ui.currentFolder = ui.folderCards[idx].name;
                    ui.search.clear();
                    filterNotes(current);
                }
            }
            break;
        }
        return false;
    }
    rebuildFull();
    return true;
}

} // namespace inkcanvas
