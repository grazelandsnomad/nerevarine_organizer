#ifndef MODLISTDELEGATE_H
#define MODLISTDELEGATE_H

#include <QStyledItemDelegate>
#include "modroles.h"

class QAbstractItemView;
class QHelpEvent;

class ModListDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    explicit ModListDelegate(QObject *parent = nullptr);

    // Horizontal indent (px) applied to mods that depend on another mod in the
    // list (leaving room for the "↳" gutter arrow). Shared by paint(),
    // editorEvent() checkbox hit-testing, and MainWindow's undo-on-click guard.
    static constexpr int kDepIndentPx = 16;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override;
    // F2 renames in place. The editor is put over the name only - the
    // columns to its right keep showing - and the typed name is reported
    // rather than written: a plain EditRole write would set the display
    // name and leave CustomName behind, so the rename would be gone on the
    // next load, with no undo step and no save.
    void updateEditorGeometry(QWidget *editor,
                              const QStyleOptionViewItem &option,
                              const QModelIndex &index) const override;
    void setModelData(QWidget *editor, QAbstractItemModel *model,
                      const QModelIndex &index) const override;
    bool helpEvent(QHelpEvent *event, QAbstractItemView *view,
                   const QStyleOptionViewItem &option,
                   const QModelIndex &index) override;

    void setAnimFrame(int frame) { m_animFrame = frame; }
    void setColVisibility(const ColVisibility &v) { m_colVis = v; }
    // Conflict arrows, the "overwritten by X" caption and the partner row wash.
    // Off draws none of them and suppresses their tooltip, so a row with a
    // conflict looks like any other. Toolbar toggle, persisted in Settings.
    void setConflictNoticesVisible(bool v) { m_conflictNotices = v; }
    // "no translation" / "N of M strings untranslated" caption, from the
    // on-demand translation scan. Same deal: off draws nothing and suppresses
    // the tooltip. Toolbar toggle, persisted in Settings.
    //
    // It does NOT gate "translation of X" and its violet wash. That pair is
    // read off two mod names rather than out of the plugins, so it is known
    // without the scan - and gating it here meant nobody saw it until they
    // pressed a button they had no reason to press. View > Translation tools
    // is the switch that turns that one off.
    void setUntranslatedNoticesVisible(bool v) { m_untranslatedNotices = v; }

signals:
    void separatorCollapseToggleClicked(const QModelIndex &index);
    void updateArrowClicked(const QModelIndex &index);
    void favoriteToggleClicked(const QModelIndex &index);
    void videoReviewClicked(const QString &url);
    // The amber superseded-file mark: opens the row's Nexus page.
    void supersededMarkClicked(const QString &nexusUrl);
    // An inline rename was committed. The window decides what the name
    // means (mod_row::renameFor), takes the undo step and saves.
    void renameCommitted(const QModelIndex &index, const QString &text);

protected:
    bool editorEvent(QEvent *event, QAbstractItemModel *model,
                     const QStyleOptionViewItem &option,
                     const QModelIndex &index) override;

private:
    // The strip the name is drawn in: from the text's left edge (past the
    // checkbox, past the dependency indent) or past a separator's toggle,
    // to where the status column starts. The rename editor is placed here,
    // so it cannot drift from the text it replaces.
    QRect nameRect(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const;
    // Where the columns on the right begin, measured from m_colVis.
    int statusLeft(const QStyleOptionViewItem &option) const;

    // Icon rects in the name zone (slots measured from the left edge of the status column).
    // Slot 0 (rightmost): update-available arrow.
    // Slot 1: conflict warning triangle.
    // Slot 2: missing-master diamond.
    // Slot 3: missing-dependency yellow circle.
    // Slot 4 (leftmost): favourite star - shown when hovered, selected, or already favourited.
    QRect updateIconRect  (const QStyleOptionViewItem &option, int statusX) const;
    QRect conflictIconRect(const QStyleOptionViewItem &option, int statusX) const;
    QRect masterIconRect  (const QStyleOptionViewItem &option, int statusX) const;
    QRect depIconRect     (const QStyleOptionViewItem &option, int statusX) const;
    QRect favoriteIconRect(const QStyleOptionViewItem &option, int statusX) const;
    // Clickable "+ / −" collapse toggle on the left of a separator row.
    QRect separatorCollapseRect(const QStyleOptionViewItem &option) const;
    // "A mod in this section has an update" arrow, right of the toggle.
    QRect separatorUpdateRect(const QStyleOptionViewItem &option) const;
    // Video-review column - centred icon inside the column rect.
    QRect videoReviewIconRect(const QStyleOptionViewItem &option, int videoX,
                              int videoW) const;

    int          m_animFrame = 0;
    bool         m_conflictNotices = true;
    bool         m_untranslatedNotices = false;
    ColVisibility m_colVis;
};

#endif // MODLISTDELEGATE_H
