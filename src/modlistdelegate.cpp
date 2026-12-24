#include "modlistdelegate.h"
#include "mod_row.h"
#include "modroles.h"
#include "row_caption.h"
#include "translator.h"
#include "video_reviews.h"
#include "separator_theme.h"
#include <QPainter>
#include <QApplication>
#include <QLineEdit>
#include <QAbstractItemView>
#include <QDateTime>
#include <QEvent>
#include <QFont>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPen>
#include <QPolygon>
#include <QStyle>
#include <QToolTip>

// A full-row wash with a 6 px stripe down each edge: the "bracketed band"
// every row highlight is drawn as. A plain 35-alpha wash scrolled past too
// easily; the stripes make the band read at a glance.
static void paintBand(QPainter *painter, const QRect &rect,
                      const QColor &tint, const QColor &stripe)
{
    painter->save();
    painter->fillRect(rect, tint);
    const int stripeW = 6;
    painter->fillRect(QRect(rect.left(), rect.top(), stripeW, rect.height()), stripe);
    painter->fillRect(QRect(rect.right() - stripeW + 1, rect.top(),
                            stripeW, rect.height()), stripe);
    painter->restore();
}

static QString relativeTimeStr(const QDateTime &dt)
{
    if (!dt.isValid()) return {};
    qint64 s = dt.secsTo(QDateTime::currentDateTime());
    if (s < 0) s = 0;

    if (s < 60)           return T("rel_just_now");
    if (s < 5*60)         return T("rel_lt_5min");
    if (s < 15*60)        return T("rel_lt_15min");
    if (s < 30*60)        return T("rel_lt_30min");
    if (s < 3600)         return T("rel_lt_1h");
    if (s < 2*3600)       return T("rel_lt_2h");
    if (s < 6*3600)       return T("rel_lt_6h");
    if (s < 12*3600)      return T("rel_lt_12h");
    if (s < 24*3600)      return T("rel_lt_24h");
    if (s < 2*86400)      return T("rel_lt_2d");
    if (s < 7*86400)      return T("rel_lt_1w");
    if (s < 14*86400)     return T("rel_lt_2w");
    if (s < 30*86400)     return T("rel_lt_1mo");
    if (s < 90*86400)     return T("rel_lt_3mo");
    if (s < 183*86400)    return T("rel_lt_6mo");
    if (s < 365*86400)    return T("rel_lt_1y");
    qint64 years = qRound(s / (365.25 * 86400));
    return T("rel_n_years").arg(years);
}

ModListDelegate::ModListDelegate(QObject *parent)
    : QStyledItemDelegate(parent) {}

void ModListDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                            const QModelIndex &index) const
{
    if (mod_row::isSeparator(index)) {
        painter->save();

        // Separator colours are authored for light mode and glare in dark mode.
        // resolve() darkens the bg toward black (keeping hue) and keeps the
        // user's label colour unless it stops reading. Live palette only, no
        // stored data touched; light mode unchanged. While any mod in the
        // list has an update waiting or on its way (SepAnyUpdate, written to
        // every separator), every separator wears a neutral grey instead -
        // deliberately all of them, so an update in a collapsed or far-away
        // section is not missed - and the colours come back when the last
        // update lands. The arrow below marks the section that holds one.
        const bool darkUi = option.palette.color(QPalette::Window).lightness() < 128;
        const bool anyUpdate     = index.data(ModRole::SepAnyUpdate).toBool();
        const bool sectionUpdate = index.data(ModRole::SepHasUpdate).toBool();
        const auto themed        = separator_theme::resolve(
            index.data(ModRole::BgColor).value<QColor>(),
            index.data(ModRole::FgColor).value<QColor>(), darkUi, anyUpdate);
        const QColor bg = themed.bg;
        const QColor fg = themed.fg;

        painter->fillRect(option.rect, bg);
        painter->setPen(QPen(bg.darker(130), 1));
        painter->drawLine(option.rect.bottomLeft(), option.rect.bottomRight());

        QFont font = option.font;
        font.setBold(true);
        font.setPointSize(font.pointSize() + 1);
        painter->setFont(font);
        painter->setPen(fg);

        bool collapsed = index.data(ModRole::Collapsed).toBool();

        // Collapse toggle: rounded square, "+" collapsed / "−" expanded, in
        // the separator fg so it reads on any bg.
        QRect btn = separatorCollapseRect(option);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        QColor btnBg = bg.lighter(115);
        if (btnBg == bg) btnBg = bg.darker(115);
        painter->setPen(QPen(fg, 1));
        painter->setBrush(btnBg);
        painter->drawRoundedRect(btn, 3, 3);
        QFont bf = option.font;
        bf.setBold(true);
        bf.setPointSize(qMax(bf.pointSize(), 10));
        painter->setFont(bf);
        painter->setPen(fg);
        // ASCII +/- so font fallback can't wreck alignment.
        painter->drawText(btn, Qt::AlignCenter,
                          collapsed ? QStringLiteral("+") : QStringLiteral("−"));
        painter->restore();

        // A mod in THIS section has an update waiting or in progress: the mod
        // rows' green arrow, right of the toggle, on the grey band. The grey
        // alone said something was unfinished somewhere; this says where. The
        // section's own header is visible even when the section is collapsed,
        // so a collapsed section's update is not hidden.
        if (sectionUpdate) {
            const QRect g = separatorUpdateRect(option);
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(30, 160, 30));
            painter->drawRoundedRect(g, 3, 3);
            painter->setBrush(Qt::white);
            const QRect t = g.adjusted(g.width() / 4, g.height() / 3, -g.width() / 4,
                                       -g.height() / 3);
            QPolygon    tri;
            tri << QPoint(t.left(), t.top()) << QPoint(t.right(), t.top())
                << QPoint(t.center().x(), t.bottom());
            painter->drawPolygon(tri);
            painter->restore();
        }

        // Active/total count on the right.
        QString countStr;
        QVariant tv = index.data(ModRole::TotalCount);
        if (tv.isValid()) {
            int active = index.data(ModRole::ActiveCount).toInt();
            int total  = tv.toInt();
            if (total > 0)
                countStr = QString("(%1/%2)").arg(active).arg(total);
        }

        // Reserve the count's space before the title, else long names bleed
        // into it. Measure with the count font so elision is right.
        int countReserve = 0;
        if (!countStr.isEmpty()) {
            QFont cf = painter->font();
            cf.setBold(false);
            cf.setPointSize(qMax(cf.pointSize() - 1, 7));
            countReserve = QFontMetrics(cf).horizontalAdvance(countStr) + 16;
        }

        // Title spans from the +/- button (or the update arrow) to the count
        // zone.
        const int titleFrom =
            sectionUpdate ? separatorUpdateRect(option).right() : btn.right();
        QRect textRect = option.rect.adjusted(titleFrom - option.rect.left() + 8, 0,
                                              -12 - countReserve, 0);
        // Elide, don't clip mid-glyph; full name is in the tooltip.
        const QString rawTitle = index.data(Qt::DisplayRole).toString();
        const QString elided   = painter->fontMetrics().elidedText(
            rawTitle, Qt::ElideRight, textRect.width());
        painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, elided);

        if (!countStr.isEmpty()) {
            QFont cf = painter->font();
            cf.setBold(false);
            cf.setPointSize(qMax(cf.pointSize() - 1, 7));
            QFont saved = painter->font();
            painter->setFont(cf);
            QColor dim = fg;
            dim.setAlphaF(0.75);
            painter->setPen(dim);
            QRect countRect = option.rect.adjusted(0, 0, -8, 0);
            painter->drawText(countRect, Qt::AlignVCenter | Qt::AlignRight, countStr);
            painter->setFont(saved);
            painter->setPen(fg);
        }

        painter->restore();
        return;
    }

    // Mod item: right-side zones.
    const int videoW    = m_colVis.videoReview ? m_colVis.wVideoReview : 0;
    const int sizeW     = m_colVis.size    ? m_colVis.wSize    : 0;
    const int annotW    = m_colVis.annot   ? m_colVis.wAnnot   : 0;
    const int relTimeW  = m_colVis.relTime ? m_colVis.wRelTime : 0;
    const int dateW     = m_colVis.date    ? m_colVis.wDate    : 0;
    const int statusW   = m_colVis.status  ? m_colVis.wStatus  : 0;
    const int totalRight = statusW + dateW + relTimeW + annotW + sizeW + videoW;

    const int videoX   = option.rect.right() - videoW;
    const int sizeX    = videoX   - sizeW;
    const int annotX   = sizeX    - annotW;
    const int relTimeX = annotX   - relTimeW;
    const int dateX    = relTimeX - dateW;
    const int statusX  = dateX    - statusW;

    // Paint normal item (bg, checkbox, name) clipped to the name zone.
    // Rows depending on another in-list mod indent one step to show the
    // parent-child relation, with a "↳" in the gutter. Checkbox moves with
    // the rect; child still toggles independently of parent.
    const bool indented = index.data(ModRole::HasInListDependency).toBool();
    const int indentPx  = indented ? kDepIndentPx : 0;

    const InstallStatus installStatus = mod_row::installStatusOf(index);
    QStyleOptionViewItem nameOpt = option;
    if (installStatus == InstallStatus::Installing)
        nameOpt.rect.setBottom(nameOpt.rect.bottom() - 6); // leave room for bar
    if (indented)
        nameOpt.rect.setLeft(nameOpt.rect.left() + indentPx);

    // Utility-mod tint: muted grey to separate framework/library mods from
    // content mods. Skipped on selected rows so selection dominates. Fill via
    // the painter directly; QCommonStyle ignores backgroundBrush on most
    // platforms, only the palette::Base route works.
    const bool isUtility = index.data(ModRole::IsUtility).toBool();
    const bool selected  = (option.state & QStyle::State_Selected);
    const bool updateAvail = index.data(ModRole::UpdateAvailable).toBool();
    const QColor utilityTint(190, 190, 190);
    const QColor updateTint(30, 160, 30);

    // Conflict caption: "overwritten by <mod>" / "overwrites <mod>", right
    // aligned in the name zone. The arrows say a row wins or loses; only the
    // name says against whom, and hovering every row of a 380-mod list to find
    // out is not an answer. Reserved out of the name's width below so a long
    // mod name elides instead of running underneath it.
    // Two halves, each in its own direction's colour: green for what this mod
    // wins, the "lose" half for what the user has to act on. Anchored right,
    // the lose half last, so that when space runs out it is the "overwrites"
    // half that elides. Which text takes the lose half is row_caption's call,
    // precedence and all.
    row_caption::Inputs ci;
    ci.conflictNotices = m_conflictNotices;
    if (m_conflictNotices) {
        ci.overwrites    = index.data(ModRole::ConflictOverwrites).toStringList();
        ci.overwrittenBy = index.data(ModRole::ConflictOverwrittenBy).toStringList();
        ci.sameRecords   = index.data(ModRole::ConflictSameRecords).toStringList();
    }
    ci.translationNotices = m_untranslatedNotices;
    // The pair is worked out from two names and costs nothing, so it is read
    // whatever the toggle says - see row_caption.h. The three below are the
    // scan's, and are only there to read once it has run.
    ci.isTranslationOfOther   = index.data(ModRole::IsTranslationOfOther).toBool();
    ci.translationAboveSource = index.data(ModRole::TranslationAboveSource).toBool();
    ci.translationPartner     = index.data(ModRole::TranslationPartner).toString();
    if (m_untranslatedNotices) {
        ci.translationState      = index.data(ModRole::TranslationState).toInt();
        ci.translationInProgress = index.data(ModRole::TranslationInProgress).toInt();
        ci.translationDetail     = index.data(ModRole::TranslationDetail).toStringList();
    }
    const row_caption::Caption caption = row_caption::choose(ci);
    QString capWin  = caption.win;
    QString capLose = caption.lose;
    // Gap, not a separator glyph: eliding the win half would swallow a trailing
    // "·" and run the two halves together.
    const int capGap = (!capWin.isEmpty() && !capLose.isEmpty()) ? 12 : 0;
    // Deep tones on a light row, bright ones on anything dark - the selection
    // fill and dark mode both swallow the deep pair, and the conflict wash is
    // painted in these same hues, so a fixed colour goes near-invisible on the
    // row it matters most on.
    //
    // The untranslated wash below does NOT make a row dark: at alpha 105 over a
    // white base it lands around lightness 200 - light pink, not deep red - so
    // the caption on it still wants the deep tone. Checked by rendering it.
    const bool darkRow = selected
        || option.palette.color(QPalette::Base).lightness() < 128;
    const QColor capWinColor  = darkRow ? QColor(120, 225, 145) : QColor( 38, 135, 58);
    // Violet for the record clash: a hue nothing else in the row uses, because
    // it is a different axis from the win/lose pair, not a third degree of it.
    // Red for a mod with no translation at all, and the same orange as
    // "overwritten by" for a partial one - it is the same shape of problem,
    // something is there but not doing its whole job.
    // Dark orange for work in progress - deliberately not the red of "nobody
    // has translated this", because the answer to that one is now "you are".
    // Violet for "translation of X" - the colour the user asked for, and
    // deliberately warmer than the record-clash purple below it so the two
    // read apart across rows. They can never collide on one row: this caption
    // only fills a slot nothing else wanted.
    QColor capLoseColor;
    switch (caption.loseKind) {
    case row_caption::LoseKind::InProgress:
        capLoseColor = darkRow ? QColor(255, 178,  92) : QColor(204, 102, 0);   break;
    case row_caption::LoseKind::NoTranslation:
    case row_caption::LoseKind::TranslationAboveSource:
        capLoseColor = darkRow ? QColor(255, 190, 190) : QColor(140, 12, 12);   break;
    case row_caption::LoseKind::TranslationOf:
        // Half saturation, to match the wash below. 4.8:1 on a light row,
        // 10.1:1 on a dark one - both still comfortably readable.
        capLoseColor = darkRow ? QColor(237, 202, 245) : QColor(142, 96, 162);  break;
    case row_caption::LoseKind::SameRecords:
        capLoseColor = darkRow ? QColor(190, 155, 250) : QColor(110, 70, 185);  break;
    case row_caption::LoseKind::OverwrittenBy:
    case row_caption::LoseKind::PartlyTranslated:
    case row_caption::LoseKind::None:
        capLoseColor = darkRow ? QColor(250, 175,  90) : QColor(185, 88,   0);  break;
    }

    QFont captionFont = option.font;
    captionFont.setPointSize(qMax(option.font.pointSize() - 1, 7));
    const QFontMetrics captionFm(captionFont);

    // Stop the name (and the caption) before whatever icons this row actually
    // paints, so a narrow window elides instead of running the title under
    // them. Slots 0-3 only: the favourite star comes and goes with hover, and
    // re-eliding the name under the cursor would just twitch.
    int iconLeft = statusX;
    auto claimSlot = [&](const QRect &r) { iconLeft = qMin(iconLeft, r.left()); };
    if (index.data(ModRole::UpdateAvailable).toBool()
        || !index.data(ModRole::FileSuperseded).toString().isEmpty())
        claimSlot(updateIconRect(option, statusX));
    if (m_conflictNotices && index.data(ModRole::HasConflict).toBool())
        claimSlot(conflictIconRect(option, statusX));   // no icon, no reservation
    if (index.data(ModRole::HasMissingMaster).toBool())
        claimSlot(masterIconRect(option, statusX));
    if (index.data(ModRole::HasMissingDependency).toBool())
        claimSlot(depIconRect(option, statusX));
    // The star's slot is claimed whenever there is a caption to protect, not
    // when the star happens to be showing - it appears on hover, and a caption
    // that reflowed under the cursor would be worse than a little lost width.
    if (!capWin.isEmpty() || !capLose.isEmpty())
        claimSlot(favoriteIconRect(option, statusX));
    if (iconLeft < statusX)
        nameOpt.rect.setRight(qMax(nameOpt.rect.left(), iconLeft - 6));
    const int captionRight = iconLeft - 6;
    // +2px slack on each half. Reserving exactly horizontalAdvance() means the
    // draw below elides at its own natural width: hinting rounds the painted
    // run a hair wider than the metric, so a caption that fits perfectly still
    // came out as "no translati..." with half the row empty beside it.
    constexpr int kCapSlack = 2;
    int capWinW  = capWin.isEmpty()  ? 0 : captionFm.horizontalAdvance(capWin)  + kCapSlack;
    int capLoseW = capLose.isEmpty() ? 0 : captionFm.horizontalAdvance(capLose) + kCapSlack;
    if (capWinW + capLoseW > 0) {
        // Never eat the whole name: the caption gets whatever is left once the
        // name has ~120px, and drops entirely below a readable width.
        const int avail = captionRight - 12 - capGap - (nameOpt.rect.left() + 120);
        if (capWinW + capLoseW > avail) {
            capWinW = qMax(0, avail - capLoseW);   // the win half yields first
            if (capWinW < 40) { capWinW = 0; capWin.clear(); }
            if (capLoseW > avail) capLoseW = qMax(0, avail);
            if (capLoseW < 40) { capLoseW = 0; capLose.clear(); }
        }
        if (capWinW + capLoseW > 0)
            nameOpt.rect.setRight(captionRight - 12 - capGap - capWinW - capLoseW);
    }

    painter->save();
    painter->setClipRect(QRect(option.rect.left(), option.rect.top(),
                               statusX - option.rect.left(), option.rect.height()));
    if (updateAvail && !selected) {
        // Green wash so pending-update rows can't be missed; white text.
        painter->fillRect(option.rect, updateTint);
        nameOpt.palette.setColor(QPalette::Base,            updateTint);
        nameOpt.palette.setColor(QPalette::AlternateBase,   updateTint);
        nameOpt.palette.setColor(QPalette::Window,          updateTint);
        nameOpt.palette.setColor(QPalette::Text,            Qt::white);
        nameOpt.palette.setColor(QPalette::WindowText,      Qt::white);
        nameOpt.palette.setColor(QPalette::HighlightedText, Qt::white);
        nameOpt.backgroundBrush = QBrush(updateTint);
    } else if (isUtility && !selected) {
        // Fill the name zone so the alternating-row colour doesn't bleed.
        painter->fillRect(option.rect, utilityTint);
        // Force the palette so the base delegate's fill picks up the tint.
        nameOpt.palette.setColor(QPalette::Base,          utilityTint);
        nameOpt.palette.setColor(QPalette::AlternateBase, utilityTint);
        nameOpt.palette.setColor(QPalette::Window,        utilityTint);
        nameOpt.backgroundBrush = QBrush(utilityTint);
    }
    QStyledItemDelegate::paint(painter, nameOpt, index);

    if (capWinW + capLoseW > 0) {
        painter->setFont(captionFont);
        auto drawHalf = [&](const QString &text, int w, int right, const QColor &c) {
            if (w <= 0 || text.isEmpty()) return;
            painter->setPen(c);
            const QRect r(right - w, option.rect.top(), w, option.rect.height());
            painter->drawText(r, Qt::AlignVCenter | Qt::AlignRight,
                              captionFm.elidedText(text, Qt::ElideRight, w));
        };
        const int right = captionRight - 8;
        drawHalf(capLose, capLoseW, right,                     capLoseColor);
        drawHalf(capWin,  capWinW,  right - capLoseW - capGap, capWinColor);
    }
    painter->restore();

    if (indented) {
        painter->save();
        // Dimmed gutter arrow; hard-coded colour like the other accents.
        QColor arrowColor = option.palette.color(QPalette::Mid);
        if (!arrowColor.isValid() || arrowColor.alpha() == 0)
            arrowColor = QColor(140, 140, 140);
        painter->setPen(arrowColor);
        QRect gutter(option.rect.left() + 2, option.rect.top(),
                     indentPx - 2, option.rect.height());
        painter->drawText(gutter,
                          Qt::AlignVCenter | Qt::AlignLeft,
                          QStringLiteral("↳"));
        painter->restore();
    }

    // Dependency highlight: full-row tint + bookended stripes.
    //   1 = dependency of the selected mod  → green
    //   2 = uses the selected mod           → blue/purple
    const int hlRole = index.data(ModRole::HighlightRole).toInt();
    if (hlRole > 0) {
        const bool isDep = (hlRole == 1);
        paintBand(painter, option.rect,
                  isDep ? QColor(60, 200, 100, 115) : QColor(100, 140, 240, 90),
                  isDep ? QColor(30, 170,  70)      : QColor(70, 110, 220));
    }

    // Conflict highlight: while a mod is selected, its conflict partners are
    // washed in the colour of who wins, so the pair reads off the list without
    // opening anything.
    //   1 = the selected mod overwrites this row  → orange (this row loses)
    //   2 = this row overwrites the selected mod  → green  (this row wins)
    // Same colours as the row's own arrows. Only when the dependency highlight
    // isn't already claiming the row; a mod can be both and two washes would
    // just muddy each other.
    const int conflictHl = m_conflictNotices
        ? index.data(ModRole::ConflictHighlight).toInt() : 0;
    if (hlRole == 0 && conflictHl > 0) {
        const bool rowWins = (conflictHl == 2);
        paintBand(painter, option.rect,
                  rowWins ? QColor( 46, 160, 67, 105) : QColor(210, 120, 20, 105),
                  rowWins ? QColor( 46, 160, 67)      : QColor(210, 100,  0));
    }

    // Untranslated wash. Unlike the two above this one is STANDING, not
    // selection-relative: "nothing translates this mod" is true whatever row
    // happens to be selected, and it is the answer the user turned the toggle
    // on to get - a caption alone is easy to miss when scanning a long list.
    //
    // Red for no translation at all, amber for a partial one, matching the
    // caption. Yields to either selection-relative wash, which is about the row
    // the user is looking at right now; the toggle can simply be turned off if
    // the standing colour is in the way.
    const int translationHl = m_untranslatedNotices
        ? index.data(ModRole::TranslationState).toInt() : 0;
    // A mod being worked on washes orange even when the scan has nothing to
    // say about it - the row is worth finding again tomorrow either way.
    const int startedHl = m_untranslatedNotices
        ? index.data(ModRole::TranslationInProgress).toInt() : 0;
    // Good news washes last and washes lightest. A completed pair must never
    // colour over a conflict, an untranslated warning or a selection - those
    // are all things to act on, and this is a thing to notice.
    //
    // Not gated on the toggle: the pair is read off two mod names, so it is
    // known from the moment the translation is installed, and waiting for a
    // scan the user has to ask for meant it was never seen. The two reads
    // above already yield 0 while the toggle is off, so the order below still
    // holds exactly as written.
    const bool aboveSourceHl = index.data(ModRole::TranslationAboveSource).toBool();
    const bool pairHl = hlRole == 0 && conflictHl == 0
                     && translationHl == 0 && startedHl == 0
                     && !aboveSourceHl
                     && index.data(ModRole::IsTranslationOfOther).toBool();
    // A translation sitting above the mod it translates gets the urgent red
    // band even with the scan toggle off - the source mod overwrites it until
    // the user moves it below.
    if (hlRole == 0 && conflictHl == 0 && aboveSourceHl)
        paintBand(painter, option.rect, QColor(200,  50,  50, 105), QColor(200,  40,  40));
    // Half strength: this one is on every translation in a list, standing,
    // and at full violet a Spanish list read as pages of purple. The wash
    // loses half its alpha and the stripe half its saturation.
    else if (pairHl)
        paintBand(painter, option.rect, QColor(156, 39, 176, 20), QColor(156, 103, 170));
    if (hlRole == 0 && conflictHl == 0 && !aboveSourceHl && (translationHl > 0 || startedHl > 0)) {
        const bool none = (translationHl == 1);
        QColor tint   = none ? QColor(200,  50,  50, 105) : QColor(210, 150, 20, 95);
        QColor stripe = none ? QColor(200,  40,  40)      : QColor(210, 140,  0);
        if (startedHl > 0) {
            tint   = QColor(245, 124,   0, 100);
            stripe = QColor(240, 120,   0);
        }
        paintBand(painter, option.rect, tint, stripe);
    }

    // Update-available icon: green down-triangle (slot 0, left of status).
    // Click routes to MainWindow::onInstallFromNexus via updateArrowClicked.
    if (index.data(ModRole::UpdateAvailable).toBool()) {
        QRect iconRect = updateIconRect(option, statusX);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        // White on the green fill; selected rows get contrast from highlight.
        painter->setBrush(Qt::white);

        const int cx = iconRect.center().x();
        QPolygon tri;
        tri << QPoint(iconRect.left(),  iconRect.top())
            << QPoint(iconRect.right(), iconRect.top())
            << QPoint(cx,               iconRect.bottom());
        painter->drawPolygon(tri);
        painter->restore();
    } else if (!index.data(ModRole::FileSuperseded).toString().isEmpty()) {
        // The installed file is archived or replaced on its Nexus page
        // (file_status): an amber "!" in the same slot. Not the green arrow -
        // the newer file may be on another page, so this informs rather than
        // offers a one-click update. Click opens the page.
        QRect iconRect = updateIconRect(option, statusX);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(0xE0, 0x9A, 0x1F));
        painter->drawEllipse(iconRect);
        QFont f = painter->font();
        f.setBold(true);
        f.setPixelSize(qMax(8, iconRect.height() - 3));
        painter->setFont(f);
        painter->setPen(Qt::white);
        painter->drawText(iconRect, Qt::AlignCenter, QStringLiteral("!"));
        painter->restore();
    }

    // Conflict direction arrows (slot 1), on every conflicting row.
    //   green ▲ - this mod overwrites one above it (its copy is the live one)
    //   orange ▼ - a mod below overwrites this one (its copy is dead)
    // Both when the mod sits mid-stack, winning against some and losing to
    // others. The arrow points at the row it acts on, which is the whole
    // question a translation raises: it only applies if it sits BELOW the mod
    // it translates. This used to be one orange "!" shown on the selected row
    // only, which flagged that a conflict existed and never said who won.
    if (m_conflictNotices) {
        const bool over  = !index.data(ModRole::ConflictOverwrites).toStringList().isEmpty();
        const bool under = !index.data(ModRole::ConflictOverwrittenBy).toStringList().isEmpty();
        const bool sameRecords =
            !index.data(ModRole::ConflictSameRecords).toStringList().isEmpty();
        if (!over && !under && sameRecords) {
            // No arrow: nothing about this list's order decides a record clash.
            // Two violet bars, an "=" for "these plugins write the same thing".
            const QRect slot = conflictIconRect(option, statusX);
            painter->save();
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(130, 90, 200));
            const int w = slot.width() - 4, x = slot.left() + 2;
            const int cy = slot.center().y();
            painter->drawRect(QRect(x, cy - 4, w, 3));
            painter->drawRect(QRect(x, cy + 1, w, 3));
            painter->restore();
        }
        if (over || under) {
            const QRect slot = conflictIconRect(option, statusX);
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(Qt::NoPen);

            // One arrow centred, two side by side sharing the slot.
            const int aw  = (over && under) ? (slot.width() - 2) / 2 : slot.width() - 4;
            const int top = slot.top() + 1;
            const int bot = slot.bottom() - 1;
            int x = (over && under) ? slot.left()
                                    : slot.left() + (slot.width() - aw) / 2;

            auto arrow = [&](bool up, const QColor &c) {
                painter->setBrush(c);
                const int cx = x + aw / 2;
                QPolygon tri;
                if (up) tri << QPoint(cx, top) << QPoint(x, bot) << QPoint(x + aw, bot);
                else    tri << QPoint(x, top) << QPoint(x + aw, top) << QPoint(cx, bot);
                painter->drawPolygon(tri);
                x += aw + 2;
            };

            if (over)  arrow(true,  QColor( 46, 160,  67));
            if (under) arrow(false, QColor(210, 100,   0));
            painter->restore();
        }
    }

    // Missing-master icon: red diamond with ? (slot 2)
    if (index.data(ModRole::HasMissingMaster).toBool()) {
        QRect iconRect = masterIconRect(option, statusX);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(200, 50, 50));

        int cx  = iconRect.center().x();
        int cy  = iconRect.center().y();
        int w   = iconRect.width();
        int h   = iconRect.height();
        QPolygon diamond;
        diamond << QPoint(cx, cy - h / 2)
                << QPoint(cx + w / 2, cy)
                << QPoint(cx, cy + h / 2)
                << QPoint(cx - w / 2, cy);
        painter->drawPolygon(diamond);

        painter->setPen(QPen(Qt::white, 1.5));
        painter->setFont([&]() {
            QFont f = option.font;
            f.setBold(true);
            f.setPointSize(qMax(f.pointSize() - 2, 6));
            return f;
        }());
        painter->drawText(iconRect, Qt::AlignHCenter | Qt::AlignVCenter, "?");
        painter->restore();
    }

    // Favourite star (slot 4): gold ★ when favourited, dim ☆ on hover/select.
    {
        const bool isFav  = index.data(ModRole::IsFavorite).toBool();
        const bool hovered = option.state & QStyle::State_MouseOver;
        if (isFav || hovered || selected) {
            QRect iconRect = favoriteIconRect(option, statusX);
            painter->save();
            painter->setRenderHint(QPainter::TextAntialiasing, true);
            QFont starFont = option.font;
            // Bump glyph size to fill the 22px slot (11pt looked tiny in it).
            starFont.setPointSize(qMax(option.font.pointSize() + 4, 16));
            painter->setFont(starFont);
            if (isFav) {
                painter->setPen(QColor(220, 170, 0));
                painter->drawText(iconRect, Qt::AlignCenter, QStringLiteral("★"));
            } else {
                // Ghost star: gold preview at mid opacity so it stays visible
                // on normal and selection-highlight backgrounds. alpha 55 (~21%)
                // was near-invisible, especially when selected.
                QColor ghost(220, 170, 0, hovered ? 180 : 110);
                painter->setPen(ghost);
                painter->drawText(iconRect, Qt::AlignCenter, QStringLiteral("☆"));
            }
            painter->restore();
        }
    }

    // Missing-dependency icon: yellow circle with ! (slot 3)
    if (index.data(ModRole::HasMissingDependency).toBool()) {
        QRect iconRect = depIconRect(option, statusX);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(230, 185, 40));
        painter->drawEllipse(iconRect);

        painter->setPen(QPen(Qt::black, 1.5));
        painter->setFont([&]() {
            QFont f = option.font;
            f.setBold(true);
            f.setPointSize(qMax(f.pointSize() - 2, 6));
            return f;
        }());
        painter->drawText(iconRect, Qt::AlignHCenter | Qt::AlignVCenter, "!");
        painter->restore();
    }

    if (totalRight == 0) return;

    // Fill background for all right zones (matches selection state).
    auto paintZoneBg = [&](QRect r) {
        QStyleOptionViewItem bg = option;
        bg.rect = r;
        bg.text.clear();
        bg.features &= ~QStyleOptionViewItem::HasCheckIndicator;
        bg.features &= ~QStyleOptionViewItem::HasDecoration;
        const QWidget *w = option.widget;
        QStyle *style = w ? w->style() : QApplication::style();
        style->drawPrimitive(QStyle::PE_PanelItemViewItem, &bg, painter, w);
    };
    paintZoneBg(QRect(statusX, option.rect.top(), totalRight, option.rect.height()));

    bool sel = option.state & QStyle::State_Selected;
    const bool updateRow = updateAvail && !sel;
    if (updateRow) {
        painter->fillRect(QRect(statusX, option.rect.top(),
                                totalRight, option.rect.height()),
                          updateTint);
    }
    QPen dividerPen(sel ? QColor(255, 255, 255, 60)
                        : (updateRow ? QColor(255, 255, 255, 90)
                                     : QColor(190, 190, 205)), 1);

    // Progress bar for downloading/extracting items.
    if (installStatus == InstallStatus::Installing) {
        QVariant pv = index.data(ModRole::DownloadProgress);
        int nameZoneRight = statusX - 1;
        int barH  = 4;
        int barY  = option.rect.bottom() - barH - 1;
        int barX  = option.rect.left() + 4;
        int barW  = nameZoneRight - barX - 4;

        // Track background
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, false);
        painter->fillRect(barX, barY, barW, barH, QColor(200, 200, 210));

        if (!pv.isValid() || pv.toInt() < 0) {
            // Extracting: indeterminate stripe, phase-shifted per row so
            // concurrent installs don't animate in lockstep.
            int phase  = (index.row() * 137) % (barW + 24);
            int stripe = (m_animFrame * 12 + phase) % (barW + 24);
            painter->setClipRect(barX, barY, barW, barH);
            painter->fillRect(barX + stripe - 24, barY, 24, barH, QColor(210, 130, 0));
        } else {
            int filled = barW * pv.toInt() / 100;
            painter->fillRect(barX, barY, filled, barH, QColor(210, 130, 0));
        }
        painter->restore();
    }

    // Status column
    if (m_colVis.status) {
        painter->setPen(dividerPen);
        painter->drawLine(statusX, option.rect.top() + 3, statusX, option.rect.bottom() - 3);

        static const char *kSpinner[] = {"⠋","⠙","⠹","⠸","⠼","⠴","⠦","⠧","⠇","⠏"};
        QString statusText;
        QColor  statusColor;
        if (installStatus == InstallStatus::Installing) {
            statusText  = QString("%1 installing…").arg(kSpinner[m_animFrame % 10]);
            statusColor = sel ? option.palette.color(QPalette::HighlightedText)
                              : (updateRow ? QColor(Qt::white) : QColor(210, 130, 0));
        } else if (installStatus == InstallStatus::Installed
                   && index.data(ModRole::ScriptExtenderStale).toBool()) {
            // Installed, deployed, and unable to load: the game shows one
            // message box and quits. "installed" is true and useless here.
            statusText  = T("status_older_than_game");
            statusColor = sel ? option.palette.color(QPalette::HighlightedText)
                              : (updateRow ? QColor(Qt::white) : QColor(210, 130, 0));
        } else if (installStatus == InstallStatus::Installed) {
            statusText  = "● installed";
            statusColor = sel ? option.palette.color(QPalette::HighlightedText)
                              : (updateRow ? QColor(Qt::white) : QColor(40, 160, 40));
        } else if (index.data(ModRole::CreationDownloaded).toBool()) {
            // The game has downloaded this Creation; the next Deploy or Start
            // takes it over. "not installed" reads as a failure here.
            statusText  = T("status_pending_deploy");
            statusColor = sel ? option.palette.color(QPalette::HighlightedText)
                              : (updateRow ? QColor(Qt::white) : QColor(210, 130, 0));
        } else {
            statusText  = "○ not installed";
            statusColor = sel ? option.palette.color(QPalette::HighlightedText)
                              : (updateRow ? QColor(Qt::white) : QColor(150, 150, 150));
        }
        painter->save();
        QFont sf = option.font;
        sf.setPointSize(qMax(sf.pointSize() - 1, 7));
        painter->setFont(sf);
        painter->setPen(statusColor);
        painter->drawText(QRect(statusX + 5, option.rect.top(),
                                statusW - 8, option.rect.height()),
                          Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                          statusText);
        painter->restore();
    }

    // Date column
    if (m_colVis.date) {
        painter->setPen(dividerPen);
        painter->drawLine(dateX, option.rect.top() + 3, dateX, option.rect.bottom() - 3);

        QDateTime dt = index.data(ModRole::DateAdded).toDateTime();
        if (dt.isValid()) {
            painter->save();
            QFont df = option.font;
            df.setPointSize(qMax(df.pointSize() - 1, 7));
            painter->setFont(df);
            painter->setPen(sel ? option.palette.color(QPalette::HighlightedText)
                                : (updateRow ? QColor(Qt::white) : QColor(120, 120, 140)));
            painter->drawText(QRect(dateX + 5, option.rect.top(),
                                    dateW - 8, option.rect.height()),
                              Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                              dt.toString("MMM d yyyy"));
            painter->restore();
        }
    }

    // Relative-time column
    if (m_colVis.relTime) {
        painter->setPen(dividerPen);
        painter->drawLine(relTimeX, option.rect.top() + 3, relTimeX, option.rect.bottom() - 3);

        QString rel = relativeTimeStr(index.data(ModRole::DateAdded).toDateTime());
        if (!rel.isEmpty()) {
            painter->save();
            QFont rf = option.font;
            rf.setPointSize(qMax(rf.pointSize() - 1, 7));
            painter->setFont(rf);
            painter->setPen(sel ? option.palette.color(QPalette::HighlightedText)
                                : (updateRow ? QColor(Qt::white) : QColor(100, 130, 160)));
            painter->drawText(QRect(relTimeX + 5, option.rect.top(),
                                    relTimeW - 8, option.rect.height()),
                              Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                              rel);
            painter->restore();
        }
    }

    // Annotation column
    if (m_colVis.annot) {
        painter->setPen(dividerPen);
        painter->drawLine(annotX, option.rect.top() + 3, annotX, option.rect.bottom() - 3);

        QString annotation = index.data(ModRole::Annotation).toString();
        if (!annotation.isEmpty()) {
            painter->save();
            QFont f = option.font;
            f.setItalic(true);
            painter->setFont(f);
            painter->setPen(sel ? option.palette.color(QPalette::HighlightedText)
                                : (updateRow ? QColor(Qt::white) : QColor(100, 100, 130)));
            painter->drawText(QRect(annotX + 8, option.rect.top(),
                                    annotW - 12, option.rect.height()),
                              Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                              annotation);
            painter->restore();
        }
    }

    // Size column, colour-coded by footprint (>=1 GB red, >=256 MB amber, else green)
    if (m_colVis.size) {
        painter->setPen(dividerPen);
        painter->drawLine(sizeX, option.rect.top() + 3, sizeX, option.rect.bottom() - 3);

        QVariant sv = index.data(ModRole::ModSize);
        QString text;
        QColor  color = QColor(150, 150, 150);
        if (sv.isValid() && sv.toLongLong() > 0) {
            qint64 bytes = sv.toLongLong();
            const double MB = 1024.0 * 1024.0;
            const double GB = MB * 1024.0;
            if (bytes >= GB) {
                text  = QString::number(bytes / GB, 'f', 2) + " GB";
                color = QColor(200, 50, 50);     // >1 GB
            } else if (bytes >= 256 * (qint64)MB) {
                text  = QString::number(bytes / MB, 'f', 0) + " MB";
                color = QColor(200, 150, 30);    // 256 MB .. 1 GB
            } else if (bytes >= (qint64)MB) {
                text  = QString::number(bytes / MB, 'f', 0) + " MB";
                color = QColor(40, 140, 40);     // < 256 MB
            } else {
                text  = QString::number(bytes / 1024.0, 'f', 0) + " KB";
                color = QColor(40, 140, 40);
            }
        } else if (!mod_row::isInstalled(index)) {
            text = QString(QChar(0x2014)); // em-dash = not installed
        }
        if (!text.isEmpty()) {
            painter->save();
            QFont sf = option.font;
            sf.setPointSize(qMax(sf.pointSize() - 1, 7));
            painter->setFont(sf);
            painter->setPen(sel ? option.palette.color(QPalette::HighlightedText)
                                : (updateRow ? QColor(Qt::white) : color));
            painter->drawText(QRect(sizeX + 5, option.rect.top(),
                                    sizeW - 10, option.rect.height()),
                              Qt::AlignVCenter | Qt::AlignRight | Qt::TextSingleLine,
                              text);
            painter->restore();
        }
    }

    // Video-review column: glyph when a review URL is known for this mod.
    // Lookup lives in video_reviews.h (hardcoded table).
    if (m_colVis.videoReview) {
        painter->setPen(dividerPen);
        painter->drawLine(videoX, option.rect.top() + 3, videoX, option.rect.bottom() - 3);

        QString displayName = index.data(ModRole::CustomName).toString();
        if (displayName.isEmpty()) displayName = index.data(Qt::DisplayRole).toString();
        QString url = index.data(ModRole::VideoUrl).toString();
        if (url.isEmpty()) url = video_reviews::urlFor(displayName);
        if (!url.isEmpty()) {
            painter->save();
            QFont vf = option.font;
            vf.setPointSize(qMax(vf.pointSize() + 2, 13));
            painter->setFont(vf);
            painter->drawText(videoReviewIconRect(option, videoX, videoW),
                              Qt::AlignCenter, QStringLiteral("▶"));
            painter->restore();
        }
    }
}

// Update-available icon rect. statusX = left edge of the status column.
// Slot 0 (rightmost), the update arrow. Wider than other slots so the
// down-triangle reads as a "download" glyph and is easier to click. 18px is
// the max that keeps the rest of the strip (slots 1-3 at 14px, 4px gaps)
// aligned.
QRect ModListDelegate::updateIconRect(const QStyleOptionViewItem &option, int statusX) const
{
    const int iconW = 18;
    const int iconH = 14;
    int x = statusX - iconW - 4;
    int y = option.rect.top() + (option.rect.height() - iconH) / 2;
    return QRect(x, y, iconW, iconH);
}

// Slot 1: conflict warning triangle.
QRect ModListDelegate::conflictIconRect(const QStyleOptionViewItem &option, int statusX) const
{
    const int iconW = 14;
    const int iconH = 14;
    int x = statusX - 2 * (iconW + 4);
    int y = option.rect.top() + (option.rect.height() - iconH) / 2;
    return QRect(x, y, iconW, iconH);
}

// Slot 2: missing-master diamond.
QRect ModListDelegate::masterIconRect(const QStyleOptionViewItem &option, int statusX) const
{
    const int iconW = 14;
    const int iconH = 14;
    int x = statusX - 3 * (iconW + 4);
    int y = option.rect.top() + (option.rect.height() - iconH) / 2;
    return QRect(x, y, iconW, iconH);
}

// Slot 3: missing-dependency yellow circle.
QRect ModListDelegate::depIconRect(const QStyleOptionViewItem &option, int statusX) const
{
    const int iconW = 14;
    const int iconH = 14;
    int x = statusX - 4 * (iconW + 4);
    int y = option.rect.top() + (option.rect.height() - iconH) / 2;
    return QRect(x, y, iconW, iconH);
}

// Slot 4: favourite star. Drawn larger than the other icons - it's the most
// scanned marker (users eyeball the stars to find favourites) and glyph stars
// render poorly at 14px on most fonts.
QRect ModListDelegate::favoriteIconRect(const QStyleOptionViewItem &option, int statusX) const
{
    const int iconW = 22;
    const int iconH = 22;
    // Keep the star's right edge at the slot-4 boundary (statusX - 4*(14+4) =
    // statusX - 72) so it doesn't overlap slot 3.
    int x = statusX - 4 * (14 + 4) - iconW - 2;
    int y = option.rect.top() + (option.rect.height() - iconH) / 2;
    return QRect(x, y, iconW, iconH);
}

// Video-review icon, centred in its column. videoX = left edge, videoW =
// width; returns a square ~row-height minus 4px padding so the glyph doesn't
// clip.
QRect ModListDelegate::videoReviewIconRect(const QStyleOptionViewItem &option,
                                           int videoX, int videoW) const
{
    const int side = qMin(videoW - 4, option.rect.height() - 4);
    const int x = videoX + (videoW - side) / 2;
    const int y = option.rect.top() + (option.rect.height() - side) / 2;
    return QRect(x, y, side, side);
}

QRect ModListDelegate::separatorCollapseRect(const QStyleOptionViewItem &option) const
{
    const int pad = 4;
    int side = option.rect.height() - 2 * pad;
    side = qMax(14, qMin(side, 22));
    int x = option.rect.left() + 6;
    int y = option.rect.top() + (option.rect.height() - side) / 2;
    return QRect(x, y, side, side);
}

// The section-has-an-update arrow: the same square, right of the toggle.
QRect ModListDelegate::separatorUpdateRect(const QStyleOptionViewItem &option) const
{
    const QRect btn = separatorCollapseRect(option);
    return QRect(btn.right() + 6, btn.top(), btn.width(), btn.height());
}

bool ModListDelegate::helpEvent(QHelpEvent *event, QAbstractItemView *view,
                                const QStyleOptionViewItem &option,
                                const QModelIndex &index)
{
    if (event->type() == QEvent::ToolTip && mod_row::isSeparator(index) &&
        index.data(ModRole::SepHasUpdate).toBool() &&
        separatorUpdateRect(option).contains(event->pos())) {
        QToolTip::showText(event->globalPos(), T("tip_section_update"), view);
        return true;
    }

    if (event->type() == QEvent::ToolTip &&
        mod_row::isMod(index))
    {
        const int videoW   = m_colVis.videoReview ? m_colVis.wVideoReview : 0;
        const int sizeW    = m_colVis.size    ? m_colVis.wSize    : 0;
        const int annotW   = m_colVis.annot   ? m_colVis.wAnnot   : 0;
        const int relTimeW = m_colVis.relTime ? m_colVis.wRelTime : 0;
        const int dateW    = m_colVis.date    ? m_colVis.wDate    : 0;
        const int statusW  = m_colVis.status  ? m_colVis.wStatus  : 0;
        const int statusX  = option.rect.right() - videoW - sizeW - annotW - relTimeW - dateW - statusW;

        const QString superseded = index.data(ModRole::FileSuperseded).toString();
        if (index.data(ModRole::UpdateAvailable).toBool()) {
            QRect iconRect = updateIconRect(option, statusX);
            if (iconRect.contains(event->pos())) {
                QToolTip::showText(event->globalPos(),
                    superseded.isEmpty() ? T("tip_download_update")
                                         : T("tip_download_update") + QStringLiteral("\n\n") + superseded,
                    view);
                return true;
            }
        } else if (!superseded.isEmpty()) {
            QRect iconRect = updateIconRect(option, statusX);
            if (iconRect.contains(event->pos())) {
                QToolTip::showText(event->globalPos(),
                    superseded + QStringLiteral("\n\n") + T("file_superseded_click"), view);
                return true;
            }
        }

        if (m_conflictNotices && index.data(ModRole::HasConflict).toBool()) {
            QRect iconRect = conflictIconRect(option, statusX);
            if (iconRect.contains(event->pos())) {
                // Entry format: "DisplayName\tfile1\tfile2\t...\t[+N more]"
                const QStringList over  =
                    index.data(ModRole::ConflictOverwrites).toStringList();
                const QStringList under =
                    index.data(ModRole::ConflictOverwrittenBy).toStringList();

                QString tip;
                auto section = [&](const QString &heading, const QStringList &entries) {
                    if (entries.isEmpty()) return;
                    if (!tip.isEmpty()) tip += "\n\n";
                    tip += heading;
                    for (const QString &entry : entries) {
                        const QStringList parts = entry.split('\t');
                        const QStringList files = parts.mid(1);
                        tip += "\n\n";
                        tip += QString("  %1  (%2 shared file(s)):")
                                   .arg(parts.value(0)).arg(files.size());
                        for (const QString &f : files)
                            tip += "\n    " + f;
                    }
                };
                // Named for what the user has to decide, not for the mechanism:
                // "my files win" is the thing they came to check.
                section(T("tip_overwrites"),      over);
                section(T("tip_overwritten_by"), under);

                // Record clashes list a count, not filenames, and carry the
                // caveat that the plugin load order settles them - not this
                // list, which is what the arrows above answer to.
                const QStringList same =
                    index.data(ModRole::ConflictSameRecords).toStringList();
                if (!same.isEmpty()) {
                    if (!tip.isEmpty()) tip += "\n\n";
                    tip += T("tip_same_records");
                    for (const QString &entry : same) {
                        const QStringList f = entry.split('\t');
                        tip += "\n\n  " + f.value(0)
                             + QStringLiteral("  ") + T("tip_same_records_count").arg(f.value(1));
                        for (const QString &p : f.mid(2)) tip += "\n    " + p;
                    }
                }

                QToolTip::showText(event->globalPos(), tip, view);
                return true;
            }
        }

        if (index.data(ModRole::HasMissingMaster).toBool()) {
            QRect iconRect = masterIconRect(option, statusX);
            if (iconRect.contains(event->pos())) {
                // Entry format: "plugin.esp\tmaster1.esm\tmaster2.esm"
                QStringList entries = index.data(ModRole::MissingMasters).toStringList();
                QString tip = T("tip_missing_masters");
                for (const QString &entry : entries) {
                    QStringList parts = entry.split('\t');
                    QString plugin = parts.value(0);
                    QStringList masters = parts.mid(1);
                    tip += "\n\n  " + plugin + " requires:";
                    for (const QString &m : masters)
                        tip += "\n    " + m;
                }
                QToolTip::showText(event->globalPos(), tip, view);
                return true;
            }
        }

        if (index.data(ModRole::HasMissingDependency).toBool()) {
            QRect iconRect = depIconRect(option, statusX);
            if (iconRect.contains(event->pos())) {
                QStringList entries = index.data(ModRole::MissingDependencies).toStringList();
                QString tip = T("tip_missing_deps");
                for (const QString &entry : entries)
                    tip += "\n  • " + entry;
                QToolTip::showText(event->globalPos(), tip, view);
                return true;
            }
        }

        {
            const bool isFav  = index.data(ModRole::IsFavorite).toBool();
            const bool hovered = option.state & QStyle::State_MouseOver;
            const bool sel    = option.state & QStyle::State_Selected;
            if (isFav || hovered || sel) {
                QRect iconRect = favoriteIconRect(option, statusX);
                if (iconRect.contains(event->pos())) {
                    QString tip = isFav
                        ? T("tip_favourite_on")
                        : T("tip_favourite_off");
                    QToolTip::showText(event->globalPos(), tip, view);
                    return true;
                }
            }
        }

        // Misordered translation (loads above the mod it translates) explains
        // the red wash and how to fix it even when the untranslated toggle is off.
        if (event->pos().x() < statusX
            && index.data(ModRole::TranslationAboveSource).toBool()) {
            const QString partner = index.data(ModRole::TranslationPartner).toString();
            if (!partner.isEmpty()) {
                QToolTip::showText(event->globalPos(),
                                   T("tip_translation_above").arg(partner), view);
                return true;
            }
        }

        // Translation coverage has no icon slot of its own - it writes into the
        // caption - so it answers to the whole name zone instead, which is
        // where the caption the user is asking about actually is. Last, so
        // every icon above keeps its own tooltip.
        if (m_untranslatedNotices && event->pos().x() < statusX) {
            const int state   = index.data(ModRole::TranslationState).toInt();
            const int started = index.data(ModRole::TranslationInProgress).toInt();
            // Where they got to comes first: it is the reason the row is
            // orange, and it is the only line here they can act on today.
            if (started > 0) {
                QString tip = T("tip_translation_started").arg(started);
                if (state == 1)
                    tip += "\n\n" + T("tip_translation_none_yet");
                else if (state == 2)
                    tip += "\n\n" + T("tip_translation_partial_short");
                QToolTip::showText(event->globalPos(), tip, view);
                return true;
            }
            if (state != 0) {
                // "partner\ttranslatable\tidentical\tcommon\tunpaired",
                // plugins, blank, then samples - packed by
                // MainWindow::onTranslationsScanned.
                const QStringList d    = index.data(ModRole::TranslationDetail).toStringList();
                const QStringList head = d.value(0).split('\t');
                const int blank        = d.indexOf(QString(), 1);
                const QStringList plugins = (blank > 1) ? d.mid(1, blank - 1) : QStringList();
                const QStringList samples = (blank >= 0) ? d.mid(blank + 1) : QStringList();
                const int unpaired     = head.value(4).toInt();

                QString tip;
                if (state == 1) {
                    tip = T("tip_translation_none").arg(head.value(1));
                } else if (unpaired > 0) {
                    // Amber for a plugin nothing translates, not for lines a
                    // translator left alone: there are no unchanged lines to
                    // count here, and quoting the paired plugin's figures
                    // would describe the half that is finished.
                    tip = T("tip_translation_plugin_gap")
                              .arg(head.value(0)).arg(unpaired);
                } else {
                    tip = T("tip_translation_partial")
                              .arg(head.value(0), head.value(2), head.value(3));
                }
                if (!plugins.isEmpty()) {
                    tip += "\n\n" + T("tip_plugins");
                    for (const QString &p : plugins) tip += "\n  " + p;
                }
                if (!samples.isEmpty()) {
                    tip += "\n\n" + T("tip_still_same");
                    for (const QString &s : samples)
                        tip += "\n  " + s.left(60);
                }
                // Said plainly, because the count alone invites the wrong
                // conclusion: names that are the same word in both languages
                // are supposed to show up here. Only where a count was given:
                // a mod flagged for a plugin nobody translated has none.
                if (state == 1 || !samples.isEmpty())
                    tip += "\n\n" + T("tip_proper_nouns");
                QToolTip::showText(event->globalPos(), tip, view);
                return true;
            }
        }
    }
    return QStyledItemDelegate::helpEvent(event, view, option, index);
}

bool ModListDelegate::editorEvent(QEvent *event, QAbstractItemModel *model,
                                  const QStyleOptionViewItem &option,
                                  const QModelIndex &index)
{
    // Separator +/- button: single-click toggles without opening edit.
    if (event->type() == QEvent::MouseButtonRelease &&
        mod_row::isSeparator(index))
    {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton &&
            separatorCollapseRect(option).contains(me->pos()))
        {
            emit separatorCollapseToggleClicked(index);
            return true;
        }
    }

    // Update-available down-arrow: left-click starts the update (re-install
    // via fetchModFiles). Without this hook the icon was just decorative.
    if (event->type() == QEvent::MouseButtonRelease &&
        mod_row::isMod(index) &&
        index.data(ModRole::UpdateAvailable).toBool())
    {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            // Recompute statusX (right edge of name zone) the same way paint()
            // does, since updateIconRect places the icon off it.
            const int videoW    = m_colVis.videoReview ? m_colVis.wVideoReview : 0;
            const int sizeW     = m_colVis.size    ? m_colVis.wSize    : 0;
            const int annotW    = m_colVis.annot   ? m_colVis.wAnnot   : 0;
            const int relTimeW  = m_colVis.relTime ? m_colVis.wRelTime : 0;
            const int dateW     = m_colVis.date    ? m_colVis.wDate    : 0;
            const int statusW   = m_colVis.status  ? m_colVis.wStatus  : 0;
            const int statusX   = option.rect.right() - videoW - sizeW - annotW - relTimeW - dateW - statusW;
            if (updateIconRect(option, statusX).contains(me->pos())) {
                emit updateArrowClicked(index);
                return true;
            }
        }
    }
    // Superseded-file mark (no update arrow in the slot): open the mod page,
    // where the user can see what replaced the file.
    if (event->type() == QEvent::MouseButtonRelease &&
        mod_row::isMod(index) &&
        !index.data(ModRole::UpdateAvailable).toBool() &&
        !index.data(ModRole::FileSuperseded).toString().isEmpty())
    {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            const int videoW    = m_colVis.videoReview ? m_colVis.wVideoReview : 0;
            const int sizeW     = m_colVis.size    ? m_colVis.wSize    : 0;
            const int annotW    = m_colVis.annot   ? m_colVis.wAnnot   : 0;
            const int relTimeW  = m_colVis.relTime ? m_colVis.wRelTime : 0;
            const int dateW     = m_colVis.date    ? m_colVis.wDate    : 0;
            const int statusW   = m_colVis.status  ? m_colVis.wStatus  : 0;
            const int statusX   = option.rect.right() - videoW - sizeW - annotW - relTimeW - dateW - statusW;
            if (updateIconRect(option, statusX).contains(me->pos())) {
                emit supersededMarkClicked(index.data(ModRole::NexusUrl).toString());
                return true;
            }
        }
    }
    // Favourite star: left-click toggles the flag.
    if (event->type() == QEvent::MouseButtonRelease &&
        mod_row::isMod(index))
    {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            const int videoW    = m_colVis.videoReview ? m_colVis.wVideoReview : 0;
            const int sizeW     = m_colVis.size    ? m_colVis.wSize    : 0;
            const int annotW    = m_colVis.annot   ? m_colVis.wAnnot   : 0;
            const int relTimeW  = m_colVis.relTime ? m_colVis.wRelTime : 0;
            const int dateW     = m_colVis.date    ? m_colVis.wDate    : 0;
            const int statusW   = m_colVis.status  ? m_colVis.wStatus  : 0;
            const int statusX   = option.rect.right() - videoW - sizeW - annotW - relTimeW - dateW - statusW;
            if (favoriteIconRect(option, statusX).contains(me->pos())) {
                emit favoriteToggleClicked(index);
                return true;
            }
        }
    }
    // Video review icon: left-click opens the URL in the browser.
    if (event->type() == QEvent::MouseButtonRelease &&
        mod_row::isMod(index) &&
        m_colVis.videoReview)
    {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            const int videoW = m_colVis.wVideoReview;
            const int videoX = option.rect.right() - videoW;
            if (videoReviewIconRect(option, videoX, videoW).contains(me->pos())) {
                QString displayName =
                    index.data(ModRole::CustomName).toString();
                if (displayName.isEmpty())
                    displayName = index.data(Qt::DisplayRole).toString();
                QString url = index.data(ModRole::VideoUrl).toString();
                if (url.isEmpty()) url = video_reviews::urlFor(displayName);
                if (!url.isEmpty()) {
                    emit videoReviewClicked(url);
                    return true;
                }
            }
        }
    }
    // Rows with an in-list dependency are painted shifted right by kDepIndentPx
    // (leaving room for the "↳" gutter), so their checkbox lives at the shifted
    // rect. Pass the same shifted rect to QStyledItemDelegate::editorEvent so
    // left-clicking the painted checkbox toggles it.
    if (mod_row::isMod(index) && index.data(ModRole::HasInListDependency).toBool()) {
        QStyleOptionViewItem shifted = option;
        shifted.rect.setLeft(shifted.rect.left() + kDepIndentPx);
        return QStyledItemDelegate::editorEvent(event, model, shifted, index);
    }
    return QStyledItemDelegate::editorEvent(event, model, option, index);
}

QSize ModListDelegate::sizeHint(const QStyleOptionViewItem &option,
                                const QModelIndex &index) const
{
    int h = option.fontMetrics.height();
    if (mod_row::isSeparator(index))
        return QSize(0, h + 14);
    if (mod_row::isInstalling(index))
        return QSize(0, h + 16); // room for progress bar
    return QSize(0, h + 8);
}

// --- Inline rename (F2) ------------------------------------------------

int ModListDelegate::statusLeft(const QStyleOptionViewItem &option) const
{
    // Same walk right-to-left paint() does; see the column block there.
    const int videoW   = m_colVis.videoReview ? m_colVis.wVideoReview : 0;
    const int sizeW    = m_colVis.size    ? m_colVis.wSize    : 0;
    const int annotW   = m_colVis.annot   ? m_colVis.wAnnot   : 0;
    const int relTimeW = m_colVis.relTime ? m_colVis.wRelTime : 0;
    const int dateW    = m_colVis.date    ? m_colVis.wDate    : 0;
    const int statusW  = m_colVis.status  ? m_colVis.wStatus  : 0;
    return option.rect.right()
           - (videoW + sizeW + annotW + relTimeW + dateW + statusW);
}

QRect ModListDelegate::nameRect(const QStyleOptionViewItem &option,
                                const QModelIndex &index) const
{
    QRect r = option.rect;
    r.setRight(qMax(statusLeft(option), r.left() + 40));

    if (mod_row::isSeparator(index)) {
        // Past the +/- toggle, or past the section's update arrow when it
        // has one, with the same 8 px gap the title is drawn with.
        const bool sectionUpdate = index.data(ModRole::SepHasUpdate).toBool();
        const int from = sectionUpdate ? separatorUpdateRect(option).right()
                                       : separatorCollapseRect(option).right();
        r.setLeft(from + 8);
        return r;
    }

    // A mod: ask the style where it puts the label, so the editor clears the
    // checkbox exactly as the text does, indent and all.
    QStyleOptionViewItem nameOpt = option;
    nameOpt.rect = r;
    if (index.data(ModRole::HasInListDependency).toBool())
        nameOpt.rect.setLeft(nameOpt.rect.left() + kDepIndentPx);
    nameOpt.features |= QStyleOptionViewItem::HasCheckIndicator;
    const QWidget *w = option.widget;
    const QRect text = (w ? w->style() : QApplication::style())
        ->subElementRect(QStyle::SE_ItemViewItemText, &nameOpt, w);
    r.setLeft(text.isValid() ? text.left() : nameOpt.rect.left());
    return r;
}

void ModListDelegate::updateEditorGeometry(QWidget *editor,
                                           const QStyleOptionViewItem &option,
                                           const QModelIndex &index) const
{
    editor->setGeometry(nameRect(option, index));
}

void ModListDelegate::setModelData(QWidget *editor, QAbstractItemModel *model,
                                   const QModelIndex &index) const
{
    // Deliberately not QStyledItemDelegate::setModelData: writing EditRole
    // sets the display name alone. The window owns what a name means.
    Q_UNUSED(model);
    if (auto *line = qobject_cast<QLineEdit *>(editor))
        emit const_cast<ModListDelegate *>(this)
            ->renameCommitted(index, line->text());
}
