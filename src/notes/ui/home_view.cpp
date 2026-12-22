#include "../notes_ui.hpp"
#include "../document.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace inkcanvas {

void Controls::heading(Surface8& s, int x, int y, const std::string& text) {
    headings.prepare(art::masks + art::Count * 48 * 48, 95, 32, 38, layout.px(56), layout.px(67));
    for (auto ch : text) {
        int i = glyph(ch);
        headings.draw(s, layout.x(x), layout.y(y - 28), i, inkTheme);
        x += (art::advance[i] * 7 + 2) / 4;
    }
}

void Controls::wordmark(Surface8& s, int x, int y) {
    // A looping pen stroke draws the mark at the same scale as the heading.
    int color = inkTheme ? 255 : 0;
    for (int i = 0; i < 80; ++i) {
        auto point = [&](int n) {
            float t = n / 80.f;
            return Vec2{x + 125*t + 23*std::sin(t*12.56f), y + 25*std::cos(t*12.56f) - 25*t};
        };
        auto a = point(i), b = point(i+1);
        seg(s, a.x, a.y, b.x, b.y, 1.5f + 4*std::sin(i*.039f), color);
    }
}

void Controls::homeIcon(Surface8& s, int x, int y, int id, int icon, bool active, bool enabled) {
    actionIcon(s, x, y, id, icon, active, enabled, inkTheme);
}

void Controls::fittedLabel(Surface8& s, int left, int right, int y, const std::string& value,
                           bool inverse, bool centered) {
    if (nativeText && hasNonAscii(value)) {
        addLabel({left, y - 26, right, y + 26}, value, inverse);
        return;
    }
    int width = right - left;
    if (width <= 0) return;
    if (measure(value) <= width) {
        labelLeft(s, centered ? (left + right - measure(value)) / 2 : left, y, value, inverse);
        return;
    }
    // Keep the extension or the distinguishing end of a long title.
    size_t tail = value.size();
    int remaining = width - measure("...");
    while (tail && value.size() - tail < 6 && remaining > width / 2)
        remaining -= art::advance[glyph(value[--tail])];
    size_t prefix = 0;
    while (prefix < tail && (remaining -= art::advance[glyph(value[prefix])]) >= 0) ++prefix;
    auto shortened = value.substr(0, prefix) + "..." + value.substr(tail);
    labelLeft(s, centered ? (left+right-measure(shortened))/2 : left, y, shortened, inverse);
}

void Controls::field(Surface8& s, int x, int y, int width, int action, const std::string& value) {
    button(s, x, y, width, action, "");
    fittedLabel(s, x - width / 2 + 24, x + width / 2 - 24, y, value, false, true);
}

void Controls::pageControls(Surface8& s, int y) {
    int count = pageCountForScreen();
    if (count < 2) return;
    homeIcon(s, 474, y, Previous, art::Previous, false, page > 0);
    homeIcon(s, 866, y, Next, art::Next, false, page + 1 < count);
    addHit({526,y-44,814,y+44}, JumpPage);
    label(s, 670, y, std::to_string(page + 1) + " / " + std::to_string(count), inkTheme);
}

void Controls::drawHeaderTitle(Surface8& s, int x, int maxRight, int y, const std::string& value) {
    if ((!nativeText || !hasNonAscii(value)) && headingWidth(value) <= maxRight - x) {
        heading(s, x, y, value);
    } else {
        fittedLabel(s, x, maxRight, y, value, inkTheme, false);
    }
}

void Controls::drawHome(Surface8& s, const std::string& name) {
    auto home = layout;
    home.scale = std::min(s.width / 1340.f, s.height / 1340.f);
    home.span = 1340;
    home = home.anchored(670, 0, s.width / 2, 0);
    auto scope = withLayout(home);
    prepareGlyphs(54);

    const int vh = int(std::floor(s.height / home.scale));
    const int c = 670, left = 72, right = 1268, top = 80;
    const uint8_t bg = inkTheme ? 24 : 255;
    const uint8_t fg = inkTheme ? 255 : 0;
    const uint8_t cardBg = inkTheme ? 40 : 255;
    const uint8_t ruleShade = inkTheme ? 165 : 190;
    const uint8_t subRuleShade = inkTheme ? 96 : 215;

    s.clear(bg);

    auto text = [&](int y, const std::string& str) { label(s, c, y, str, inkTheme); };
    auto title = [&](int y, const std::string& str) {
        heading(s, c - headingWidth(str) / 2, y, str);
    };
    auto choice = [&](int y, int id, const std::string& caption, bool active = false) {
        button(s, c, y, 860, id, caption, active, inkTheme);
        if (active) stamp(s, 300, y, id == WriteExport || id == WelcomeDone ? art::Pen : art::Check, true);
    };
    auto headerBack = [&](int id, bool isClose) {
        homeIcon(s, left+36, top, id, isClose ? art::Close : art::Previous);
    };
    auto menuRow = [&](int y, int id, int glyph, const std::string& caption, bool selected = false) {
        if (selected) fillRoundedRect(s, layout.rect({c-430,y-44,c+430,y+44}),
                                      layout.px(16), inkTheme ? 54 : 235);
        stamp(s, c-372, y, glyph, inkTheme);
        fittedLabel(s, c-300, c+300, y, caption, inkTheme, true);
        if (selected) stamp(s, c+372, y, art::Check, inkTheme);
        addHit({c-430,y-44,c+430,y+44}, id);
    };
    // Collection size changes availability, never the positions of actions.
    auto libraryTools = [&](bool folder) {
        homeIcon(s, 744, top, New, art::Plus, true);
        homeIcon(s, 840, top, folder ? RenameFolder : NewFolder, folder ? art::Pen : art::AddFolder);
        homeIcon(s, 936, top, SortNotes, art::Sort, alphabetic, notes.size() > 1);
        homeIcon(s, 1032, top, SearchNotes, search.empty() ? art::Search : art::Close,
                 false, librarySize || !search.empty());
        homeIcon(s, 1128, top, Preferences, art::Gear);
        homeIcon(s, 1224, top, ExitHome, art::Exit);
    };

    // Top header bar
    if (screen == Screen::Library && selecting) {
        headerBack(Back, true);
        std::string selTitle = std::to_string(selectedIds.size()) + " selected";
        homeIcon(s, 1224, top, DeleteSelected, art::Trash, false,
                 selectingFolders || selectedIds.size() < librarySize);
        if (selectingFolders) homeIcon(s, 1128, top, RenameFolder, art::Pen, false, selectedIds.size() == 1);
        else homeIcon(s, 1128, top, MoveSelected, art::MoveFolder);
        drawHeaderTitle(s, left + 96, 1056, top, selTitle);
    } else if (screen == Screen::Library && !currentFolder.empty()) {
        headerBack(ExitFolder, false);
        libraryTools(true);
        drawHeaderTitle(s, left + 96, 676, top, currentFolder);
    } else if (screen == Screen::MoveFolder) {
        headerBack(Back, true);
        std::string moveTitle = selectedIds.size() == 1
            ? std::string("Move note")
            : ("Move " + std::to_string(selectedIds.size()) + " notes");
        drawHeaderTitle(s, left + 96, right - 24, top, moveTitle);
    } else if (screen == Screen::Browser) {
        headerBack(Back, true);
        drawHeaderTitle(s, left + 96, right - 24, top,
                        browserPickFolder ? "Choose folder" : "Import file");
    } else {
        wordmark(s, left, top + 6);
        heading(s, left + 150, top, "InkCanvas");
        if (screen == Screen::Library) {
            libraryTools(false);
        } else if (screen != Screen::Welcome && screen != Screen::Delete) {
            homeIcon(s, 1224, top, Back, art::Close);
        }
    }

    // Hairline header rule
    fill(s, {left, top + 56, right, top + 58}, ruleShade);

    switch (screen) {
    case Screen::Welcome:
        title(top + 140, "Quick guide");
        for (int i = 0; i < 3; ++i) {
            int y = top + 240 + i * 100;
            static constexpr int icon[] = {art::Pen, art::Move, art::Save};
            static constexpr const char* tips[] = {
                "Draw with the pen.",
                "Pan with two fingers. Pinch to zoom.",
                "Notes save automatically."
            };
            stamp(s, 274, y, icon[i], inkTheme);
            labelLeft(s, 344, y, tips[i], inkTheme);
        }
        choice(top + 576, WelcomeDone, "My notes", true);
        return;
    case Screen::Settings:
        title(top + 140, "Home theme");
        menuRow(top + 240, ThemePaper, art::Page, "Paper", !inkTheme);
        menuRow(top + 344, ThemeInk, art::Pen, "Ink", inkTheme);
        fill(s, {c - 430, top + 430, c + 430, top + 432}, subRuleShade);
        menuRow(top + 506, ShowGuide, art::Help, "Quick guide");
        menuRow(top + 610, ShowTrash, art::Trash, "Recently deleted");
        return;
    case Screen::Actions:
        if (menuIndex < notes.size()) {
            fittedLabel(s, left, right, top + 140, notes[menuIndex].title, inkTheme, true);
            menuRow(top+268, RenameRow+menuIndex, art::Pen, "Rename");
            menuRow(top+372, ShareNote, art::Export, "Share / Export");
            menuRow(top+476, MoveSelected, art::MoveFolder, "Move to folder");
            if (librarySize > 1) menuRow(top+580, DeleteRow+menuIndex, art::Trash, "Move to trash");
        }
        return;
    case Screen::Trash:
    case Screen::Purge:
        title(top + 130, screen == Screen::Trash ? "Recently deleted" : "Delete permanently?");
        if (!trashCount) {
            text(top + 244, "Trash is empty.");
            return;
        }
        fittedLabel(s, left, right, top + 226, trashTitle, inkTheme, true);
        text(top + 294, std::to_string((trashBytes + 1023)/1024) + " KiB");
        if (screen == Screen::Purge) {
            choice(top + 404, Back, "Cancel");
            choice(top + 508, ConfirmPurge, "Delete permanently");
        } else {
            choice(top + 404, RestoreNote, "Restore", true);
            choice(top + 508, PurgeNote, "Delete permanently");
            text(top + 626, std::to_string(trashIndex+1) + " / " + std::to_string(trashCount));
            homeIcon(s, c-196, top+626, Previous, art::Previous, false, trashIndex > 0);
            homeIcon(s, c+196, top+626, Next, art::Next, false, trashIndex+1 < trashCount);
        }
        return;
    case Screen::Working:
        title(top + 180, importing ? "Opening image..." : "Exporting...");
        choice(top + 310, Back, "Cancel");
        return;
    case Screen::SaveError:
        title(top + 140, "Changes not saved");
        text(top + 230, "Check free space and storage access.");
        choice(top + 348, RetrySave, "Retry", true);
        choice(top + 452, RescueCopy, "Save an editable copy");
        choice(top + 556, Back, "Keep editing");
        return;
    case Screen::Format:
        title(top + 140, "Share & Export");
        choice(top + 250, AsPDF, "PDF     Choose pages");
        choice(top + 354, AsPNG, "PNG     Visible area");
        choice(top + 458, AsSVG, "SVG     Current page");
        choice(top + 562, AsNotebook, "INDB     Editable notebook");
        return;
    case Screen::Confirm: {
        title(top + 130, "Share & Export");
        const int chipCount = std::min<int>(3, int(shareTargets.size())) + 1;
        const int chipW = 216;
        const int chipGap = 18;
        const int chipRowW = chipCount * chipW + (chipCount - 1) * chipGap;
        const int chipStartX = c - chipRowW / 2 + chipW / 2;
        const int chipY = top + 216;
        bool matchedTarget = false;
        for (int i = 0; i < chipCount - 1; ++i) {
            bool active = (exportDir == shareTargets[i].path);
            if (active) matchedTarget = true;
            button(s, chipStartX + i * (chipW + chipGap), chipY, chipW,
                   ShareTarget + i, shareTargets[i].label, active, inkTheme);
        }
        button(s, chipStartX + (chipCount - 1) * (chipW + chipGap), chipY, chipW,
               ExportPickFolder, "Folder...", !matchedTarget, inkTheme);
        field(s, c, top + 312, 860, ExportRename, exportDirLabel + " / " + exportName);
        if (format == AsPDF) {
            blitThumb(s, exportPreview, {c - 280, top + 380, c - 100, top + 620});
            button(s, c + 140, top + 460, 400, PDFRange,
                   "Pages " + std::to_string(pdfFirst) + " to " + std::to_string(pdfLast), false, inkTheme);
            label(s, c + 140, top + 540, "Fit visible content", inkTheme);
            choice(top + 700, WriteExport, "Share & Export", true);
        } else {
            choice(top + 432, WriteExport, "Share & Export", true);
        }
        return;
    }
    case Screen::Browser: {
        const int nPlaces = std::min<int>(5, int(browserPlaces.size()));
        if (nPlaces > 0) {
            const int chipGap = 16;
            const int chipW = std::min(220, (right - left - chipGap * (nPlaces - 1)) / nPlaces);
            const int rowW = nPlaces * chipW + (nPlaces - 1) * chipGap;
            const int startX = c - rowW / 2 + chipW / 2;
            const int chipY = top + 108;
            for (int i = 0; i < nPlaces; ++i) {
                bool active = (browserDir == browserPlaces[i].path);
                button(s, startX + i * (chipW + chipGap), chipY, chipW,
                       BrowserPlace + i, browserPlaces[i].label, active, inkTheme);
            }
        }
        const int crumbY = top + 206;
        homeIcon(s, left + 40, crumbY, BrowserUp, art::Previous, false, browserDir != browserRoot);
        fittedLabel(s, left + 104, right, crumbY, browserBreadcrumb, inkTheme, false);
        fill(s, {left, top + 258, right, top + 260}, subRuleShade);
        if (files.empty()) {
            text(top + 398, browserPickFolder ? "No subfolders here."
                                              : "No supported files or folders here.");
        } else {
            const int rowStart = top + 314;
            const int rowStride = 88;
            for (int i = 0; i < browserPageSize; ++i) {
                int idx = page * browserPageSize + i;
                if (idx >= int(files.size())) break;
                const auto& entry = files[idx];
                int ry = rowStart + i * rowStride;
                button(s, c, ry, 1080, File + i, "", false, inkTheme);
                if (entry.isDir) {
                    drawFolderGlyph(s, c - 494, ry, 16, 12, 0, 2.0f);
                    fittedLabel(s, c - 454, c + 470, ry, entry.name, false, false);
                    stamp(s, c + 502, ry, art::Next, false);
                } else {
                    const bool isImg = (classifyImport(entry.path) == ImportKind::Image);
                    stamp(s, c - 494, ry, isImg ? art::Picture : art::Page, false);
                    std::string sizeStr;
                    if (entry.bytes >= 1024ull * 1024ull) {
                        uint64_t tenths = (entry.bytes * 10ull + 512ull * 1024ull) / (1024ull * 1024ull);
                        sizeStr = std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " MiB";
                    } else {
                        sizeStr = std::to_string((entry.bytes + 1023ull) / 1024ull) + " KiB";
                    }
                    labelRight(s, c + 510, ry, sizeStr, false);
                    fittedLabel(s, c - 454, c + 360, ry, entry.name, false, false);
                }
            }
        }
        if (browserPickFolder)
            button(s, c, vh - 166, 520, BrowserChooseDir, "Use this folder", true, inkTheme);
        if (pageCountForScreen() > 1)
            pageControls(s, vh - 76);
        return;
    }
    case Screen::MoveFolder: {
        bool showMoveToRoot = !currentFolder.empty();
        if (!showMoveToRoot) {
            for (const auto& row : notes) {
                if (!row.folder.empty() && selectedIds.count(row.id)) {
                    showMoveToRoot = true;
                    break;
                }
            }
        }
        int actionY = top + 122;
        homeIcon(s, c-(showMoveToRoot ? 68 : 0), actionY, NewFolder, art::AddFolder);
        if (showMoveToRoot) homeIcon(s, c+68, actionY, MoveToRoot, art::Home);
        fill(s, {left, top + 186, right, top + 188}, subRuleShade);
        if (pickerFolders.empty()) {
            text(top + 280, "No other folders");
            return;
        }
        int rowStart = top + 250;
        for (int i = 0; i < pageSize; ++i) {
            int idx = page * pageSize + i;
            if (idx >= int(pickerFolders.size())) break;
            int ry = rowStart + i * 96;
            button(s, c, ry, 860, FolderPickRow + i, "", false, inkTheme);
            drawFolderGlyph(s, c - 388, ry, 16, 12, 0, 2.0f);
            fittedLabel(s, c - 352, c + 402, ry, pickerFolders[idx], false, false);
        }
        pageControls(s, vh - 86);
        return;
    }
    case Screen::Delete:
        if (deletingFolders) {
            int subY = top + 230;
            int btnBase = top + 340;
            if (selectedIds.size() == 1) {
                const std::string& fname = *selectedIds.begin();
                std::string fullTitle = "Delete \"" + fname + "\"?";
                if ((!nativeText || !hasNonAscii(fname)) && headingWidth(fullTitle) <= 1120) {
                    title(top + 140, fullTitle);
                } else {
                    title(top + 140, "Delete folder?");
                    fittedLabel(s, 130, 1210, top + 206, fname, inkTheme, true);
                    subY = top + 258;
                    btnBase = top + 360;
                }
            } else {
                title(top + 140, "Delete " + std::to_string(selectedIds.size()) + " folders?");
            }
            if (deletingFolderNoteCount > 0) {
                text(subY, std::to_string(deletingFolderNoteCount) +
                           (deletingFolderNoteCount == 1 ? " note inside." : " notes inside."));
                button(s, c, btnBase, 620, ConfirmDeleteKeepNotes, "Keep notes (move to Home)", true, inkTheme);
                if (canDeleteFolderContents) {
                    button(s, c, btnBase + 108, 620, ConfirmDeleteWithNotes, "Trash notes and delete folder", false, inkTheme);
                    button(s, c, btnBase + 216, 620, Back, "Cancel", false, inkTheme);
                } else {
                    text(btnBase + 108, "At least one note must remain.");
                    button(s, c, btnBase + 188, 620, Back, "Cancel", false, inkTheme);
                }
            } else {
                text(top + 224, selectedIds.size() == 1 ? "Empty folder." : "Empty folders.");
                button(s, 450, top + 336, 380, Back, "Cancel", false, inkTheme);
                button(s, 890, top + 336, 380, ConfirmDeleteKeepNotes, "Delete", true, inkTheme);
            }
            return;
        }
        if (selecting && !selectedIds.empty()) {
            title(top + 140, "Delete " + std::to_string(selectedIds.size()) +
                             (selectedIds.size() == 1 ? " note?" : " notes?"));
            text(top + 230, "Restore from Settings > Recently deleted.");
            button(s, 450, top + 342, 380, Back, "Cancel", false, inkTheme);
            button(s, 890, top + 342, 380, ConfirmDelete, "Move to trash", true, inkTheme);
            return;
        }
        title(top + 140, "Move this note to trash?");
        if (!deletingNote.empty()) {
            for (const auto& note : notes) {
                if (note.id != deletingNote) continue;
                fittedLabel(s, 130, 1210, top + 224, note.title, inkTheme, true);
                break;
            }
        }
        text(top + 296, "Restore from Settings > Recently deleted.");
        button(s, 450, top + 408, 380, Back, "Cancel", false, inkTheme);
        button(s, 890, top + 408, 380, ConfirmDelete, "Move to trash", true, inkTheme);
        return;
    case Screen::Library:
        break;
    }

    // Library body
    const bool showFolders = currentFolder.empty() && search.empty() && !folderCards.empty();
    if (!librarySize && notes.empty() && !showFolders) {
        drawEmptyLibrary(s, c, vh);
        return;
    }

    int curY = top + 84;
    if (!selecting && currentFolder.empty() && search.empty() && !resumeId.empty()) {
        int y = curY + 28;
        fillRoundedRect(s, layout.rect({left, y-42, right, y+42}), layout.px(16), inkTheme ? 54 : 235);
        stamp(s, left+48, y, art::Recent, inkTheme);
        fittedLabel(s, left+102, right-92, y, resumeTitle, inkTheme, false);
        stamp(s, right-44, y, art::Next, inkTheme);
        addHit({left, y-42, right, y+42}, ContinueNote);
        curY += 114;
    }
    if (showFolders) {
        const int fPages = folderPageCount();
        if (fPages > 1) curY += 12;
        const int fPage = std::clamp(folderPage, 0, std::max(0, fPages - 1));
        const int fStart = fPage * folderPageSize;
        const int fVisible = std::min(folderPageSize, int(folderCards.size()) - fStart);

        labelLeft(s, left, curY, "Folders", inkTheme);
        if (fPages > 1) {
            auto miniArrow = [&](int x, int dir, int act) {
                addHit({x - 44, curY - 44, x + 44, curY + 44}, act);
                for (int dy : {-10, 10})
                    seg(s, x + 5 * dir, curY, x - 5 * dir, curY + dy, 2.2f, fg);
            };
            if (fPage > 0) miniArrow(1004, -1, FolderPrev);
            label(s, 1123, curY, std::to_string(fPage + 1) + "/" + std::to_string(fPages), inkTheme);
            if (fPage + 1 < fPages) miniArrow(1242, 1, FolderNext);
        }

        const int fGapX = 24, fGapY = 16, fCardH = 82;
        const int fCardW = (right - left - fGapX * 2) / 3; // 382
        const int fGridTop = curY + 46;
        const int fRows = (fVisible + 2) / 3;
        for (int i = 0; i < fVisible; ++i) {
            int idx = fStart + i;
            const auto& f = folderCards[idx];
            int col = i % 3, rIdx = i / 3;
            int x0 = left + col * (fCardW + fGapX);
            int y0 = fGridTop + rIdx * (fCardH + fGapY);
            RectI card{x0, y0, x0 + fCardW, y0 + fCardH};
            int midY = y0 + fCardH / 2;

            bool isSel = selectingFolders && selectedIds.count(f.name);
            RectI edge = layout.rect(card);
            int rad = layout.px(14);
            int borderPx = std::max(1, layout.px(isSel ? 5 : 2));
            uint8_t borderCol = isSel ? fg : (inkTheme ? 140 : 120);
            fillRoundedRect(s, edge, rad, borderCol);
            fillRoundedRect(s, edge.expanded(-borderPx), std::max(0, rad - borderPx), cardBg);

            int textLeft = x0 + 74;
            if (selectingFolders) {
                drawCheckbox(s, x0 + 36, midY, isSel, fg, cardBg, 13);
                drawFolderGlyph(s, x0 + 80, midY, 15, 11, fg, 2.0f);
                textLeft = x0 + 110;
            } else {
                drawFolderGlyph(s, x0 + 40, midY, 16, 12, fg, 2.0f);
            }

            std::string countStr = std::to_string(f.count);
            labelRight(s, x0 + fCardW - 22, midY, countStr, inkTheme);
            int textRight = x0 + fCardW - 38 - measure(countStr);
            fittedLabel(s, textLeft, textRight, midY, f.name, inkTheme, false);

            addHit(card, FolderCard + i);
        }

        curY = fGridTop + fRows * fCardH + (fRows - 1) * fGapY + 20;
        fill(s, {left, curY, right, curY + 2}, subRuleShade);
        curY += 32;
    }

    // Notes section header
    std::string count = std::to_string(notes.size()) + (notes.size() == 1 ? " note" : " notes");
    if (search.empty()) {
        labelLeft(s, left, curY, count, inkTheme);
    } else {
        std::string matchLabel = count + " matching";
        labelLeft(s, left, curY, matchLabel, inkTheme);
        int end = currentFolder.empty() ? right : right - 328;
        fittedLabel(s, left + measure(matchLabel) + 28, end, curY, search, inkTheme, false);
        if (!currentFolder.empty()) {
            button(s, right - 154, curY+16, 308, SearchScope,
                   globalSearch ? "All notes" : "This folder", false, inkTheme);
            curY += 40;
        }
    }

    if (notes.empty()) {
        int msgY = std::min(vh / 2, curY + 240);
        if (!search.empty()) {
            title(msgY, "No matches");
            text(msgY + 74, "Clear the search to view all notes.");
        } else {
            text(msgY, currentFolder.empty() ? "No notes here yet." : "This folder is empty.");
        }
        return;
    }

    const int gridTop = curY + 34;
    const int pageY = vh - 76;
    drawCards(s, name, gridTop, pageY, left, right);
    pageControls(s, pageY);
}

void Controls::drawEmptyLibrary(Surface8& s, int c, int vh) {
    uint8_t color = inkTheme ? 255 : 0;
    int midY = std::min((vh + 138) / 2, 720);
    int topEdge = midY - 110;
    int botEdge = midY + 94;
    // Open sketchbook with a stitched fold and a line of handwriting.
    for (int d : {-1, 1}) {
        int x = c + 162 * d;
        seg(s, c, topEdge + 23, x, topEdge, 3, color);
        seg(s, x, topEdge, x, botEdge, 3, color);
        seg(s, x, botEdge, c, botEdge + 23, 3, color);
        seg(s, c, botEdge + 36, x + 12 * d, botEdge + 12, 2, color);
        seg(s, x + 12 * d, botEdge + 12, x + 12 * d, topEdge + 14, 2, color);
    }
    for (int y = topEdge + 26; y < botEdge + 16; y += 21) seg(s, c, y, c, y + 10, 2, color);
    wordmark(s, c - 143, midY - 15);
    for (int i = 0; i < 3; ++i)
        seg(s, c + 26, midY - 41 + i * 40, c + 134 - 16 * i, midY - 56 + i * 40, 2, color);
    label(s, c, botEdge + 96, "Tap + to create a note.", inkTheme);
}

void Controls::drawCards(Surface8& s, const std::string& name, int gridTop, int pageY, int left, int right) {
    constexpr int columns = 3, gapX = 24;
    const int cardW = (right - left - gapX * 2) / 3;
    const int gridLeft = left;

    const int bottomLimit = (pageCountForScreen() > 1) ? (pageY - 58) : (pageY + 32);
    const int availH = bottomLimit - gridTop;
    const int gapY = 24;
    const int layoutRows = (int(notes.size()) > columns) ? 2 : 1;
    const int cardH = (layoutRows == 2)
        ? std::clamp((availH - gapY) / 2, 220, 460)
        : std::clamp(availH, 260, 500);

    const bool noteSelecting = selecting && !selectingFolders;
    const uint8_t fg = inkTheme ? 255 : 0;
    const uint8_t borderNormal = inkTheme ? 155 : 138;

    for (int i = 0; i < notesPageSize; ++i) {
        int index = page * notesPageSize + i;
        if (index >= int(notes.size())) break;
        const auto& row = notes[index];
        bool isActive = (row.id == name);
        bool isSel = noteSelecting && selectedIds.count(row.id);

        int col = i % columns, rIdx = i / columns;
        int x0 = gridLeft + col * (cardW + gapX);
        int yCard = gridTop + rIdx * (cardH + gapY);
        RectI card{x0, yCard, x0 + cardW, yCard + cardH};

        const int footerH = 72;
        int footer = yCard + cardH - footerH;
        int fy = footer + footerH / 2;

        RectI edge = layout.rect(card);
        int radius = layout.px(16);
        int borderUnits = isSel ? 5 : (isActive && !selecting ? 4 : 2);
        int inset = std::max(1, layout.px(borderUnits));
        uint8_t borderCol = (isSel || (isActive && !selecting)) ? fg : borderNormal;
        fillRoundedRect(s, edge, radius, borderCol);
        fillRoundedRect(s, edge.expanded(-inset), std::max(0, radius - inset), 255);

        // Subtle sketchbook spine hairline along the left margin
        fill(s, {x0 + 16, yCard + borderUnits, x0 + (isActive && !selecting ? 21 : 18), footer},
             isActive && !selecting ? 0 : 220);

        // Centered thumbnail preview preserving portrait aspect
        int thumbAvailH = std::max(40, (footer - 14) - (yCard + 14));
        int thumbAvailW = std::max(40, cardW - 44);
        int thumbW = std::min(thumbAvailW, (thumbAvailH * 3) / 4);
        int thumbMidX = x0 + cardW / 2 + 5;
        RectI thumbBox{thumbMidX - thumbW / 2, yCard + 14, thumbMidX + thumbW / 2, footer - 14};
        if (row.thumb && !row.thumb->pixels.empty()) {
            blitThumb(s, *row.thumb, thumbBox);
        } else {
            Camera cam;
            cam.zoom = 0.35f * layout.scale;
            s.drawTemplate(TemplateType::DotGrid, cam, layout.rect(thumbBox));
        }

        // Quiet monochrome folder tag on root search results
        if (!search.empty() && (currentFolder.empty() || globalSearch) && !row.folder.empty()) {
            int tagX0 = x0 + 28;
            int tagY0 = yCard + 18;
            int tagH = 40;
            int maxTagW = cardW - 46;
            int textW = (nativeText && hasNonAscii(row.folder))
                ? std::min(maxTagW - 44, 180)
                : std::min(maxTagW - 44, measure(row.folder));
            int tagW = std::min(maxTagW, textW + 44);
            RectI tagR = layout.rect({tagX0, tagY0, tagX0 + tagW, tagY0 + tagH});
            int tagRad = layout.px(8);
            int tagBorder = std::max(1, layout.px(1));
            fillRoundedRect(s, tagR, tagRad, 130);
            fillRoundedRect(s, tagR.expanded(-tagBorder), std::max(0, tagRad - tagBorder), 255);
            drawFolderGlyph(s, tagX0 + 18, tagY0 + tagH / 2, 9, 7, 40, 1.5f);
            fittedLabel(s, tagX0 + 34, tagX0 + tagW - 8, tagY0 + tagH / 2, row.folder, false, false);
        }

        // Selection checkbox overlay
        if (noteSelecting) {
            int cbX = x0 + 44, cbY = yCard + 40;
            RectI backR = layout.rect({cbX - 18, cbY - 18, cbX + 18, cbY + 18});
            fillRoundedRect(s, backR, layout.px(8), 255);
            drawCheckbox(s, cbX, cbY, isSel, 0, 255, 14);
        }

        // Footer hairline rule
        fill(s, {x0 + 14, footer, x0 + cardW - 14, footer + 2}, 205);

        if (selecting) {
            fittedLabel(s, x0 + 18, x0 + cardW - 18, fy, row.title, false, false);
            addHit(card, Note + index);
        } else {
            addHit({x0, yCard, x0 + cardW, footer}, Note + index);
            int more = x0 + cardW - 84;
            fittedLabel(s, x0 + 18, more - 6, fy, row.title, false, false);
            addHit({x0, footer, more, yCard + cardH}, RenameRow + index);
            for (int dx : {26, 42, 58})
                s.fillCircle(layout.x(more + dx), layout.y(fy), layout.px(4), 0);
            addHit({more, footer, x0 + cardW, yCard + cardH}, MoreRow + index);
        }
    }
}

} // namespace inkcanvas
