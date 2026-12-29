#include "separatordialog.h"
#include "settings.h"
#include "translator.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QLineEdit>
#include <QPushButton>
#include <QListWidget>
#include <QLabel>
#include <QDialogButtonBox>
#include <QColorDialog>
#include <QAction>
#include <QMenu>
#include <QtGlobal>          // qEnvironmentVariableIsEmpty, not pulled in by the widgets

// `onlyFor` is a game-id prefix, empty for the categories every game has. The
// ids are the adapters' own, so one prefix covers a family: "fallout" is
// fallout3, fallout4, fallout4vr, falloutnewvegas, falloutnewvegasnvrs and
// falloutlondon, which is the same test tool_presets makes to pick xFOEdit.
// `onlyFor` carries its own default, so the forty rows that leave it out are
// not forty -Wmissing-field-initializers warnings in the tree that builds
// with -Werror.
struct Preset { QString emoji, key; QColor bg, fg; QString onlyFor = {}; };
static const QList<Preset> PRESETS = {
    {"🔊", "sep_preset_audio",        QColor("#EDD9F5"), QColor("#6B1A92")},
    {"⚖️", "sep_preset_balance",      QColor("#F5F0CC"), QColor("#6B6000")},
    {"🐛", "sep_preset_bugfixes",     QColor("#F5E2CC"), QColor("#7A3D00")},
    {"🛡️", "sep_preset_armor",        QColor("#6B1A1A"), QColor("#E8D4C8")},
    {"👥", "sep_preset_characters",   QColor("#F5D9EE"), QColor("#7A1A5C")},
    {"⚔️", "sep_preset_combat",       QColor("#F5D9D9"), QColor("#8C1A1A")},
    {"🗡️", "sep_preset_weapons",      QColor("#78788C"), QColor("#F0D890")},
    {"🏰", "sep_preset_dungeons",     QColor("#D9D9F5"), QColor("#1A1A90")},
    {"⚙️", "sep_preset_gameplay",     QColor("#CCF5F0"), QColor("#1A6860")},
    {"🖥️", "sep_preset_gui",          QColor("#EAD5F7"), QColor("#6B00AA")},
    {"🌿", "sep_preset_immersion",    QColor("#D9F5D9"), QColor("#1A6C1A")},
    {"📦", "sep_preset_items",        QColor("#F5ECD9"), QColor("#7A4E00")},
    {"🌄", "sep_preset_landscape",    QColor("#D9F5E8"), QColor("#1A6C48")},
    {"🧙", "sep_preset_magic",        QColor("#F2D9F5"), QColor("#6C1A7A")},
    {"🪄", "sep_preset_magic_only",   QColor("#3D2952"), QColor("#F5E0A8")},
    {"🗺️", "sep_preset_maps",         QColor("#CCF5F5"), QColor("#1A6868")},
    {"🎭", "sep_preset_overhauls",    QColor("#F5DDD9"), QColor("#7A2C1A")},
    {"📖", "sep_preset_quests",       QColor("#ECF5D9"), QColor("#3C6C1A")},
    {"🎨", "sep_preset_textures",     QColor("#1A1F2E"), QColor("#EC4899")},
    {"🏘️", "sep_preset_towns",        QColor("#D9F5E0"), QColor("#1A6C38")},
    {"💀", "sep_preset_monsters",     QColor("#F3E5F5"), QColor("#6A1B9A")},
    {"🐉", "sep_preset_monsters_creatures", QColor("#2E4A2B"), QColor("#F5E8B8")},
    {"🌍", "sep_preset_expansions",   QColor("#FFF5CC"), QColor("#7A5500")},
    {"🎬", "sep_preset_animations",   QColor("#D4F5D6"), QColor("#006B1A")},
    {"🛠️", "sep_preset_oaab_mods",    QColor("#5B9BD5"), QColor("#FFFFFF")},
    {"🏙️", "sep_preset_cities",       QColor("#2F4858"), QColor("#F2E8CF")},
    {"🚪", "sep_preset_interiors",    QColor("#3B2E2A"), QColor("#F4B942")},
    {"🐾", "sep_preset_companions",   QColor("#B284BE"), QColor("#3C1E5B")},
    {"📂", "sep_preset_other",        QColor("#6C757D"), QColor("#F8F9FA")},
    {"📐", "sep_preset_models",       QColor("#D4C5E8"), QColor("#4A2D73")},
    {"⏱️", "sep_preset_temp",         QColor("#FFB9A3"), QColor("#5C1F00")},
    // Utility: gold-on-dark-slate, unused by other presets so framework
    // sections don't clash with content categories.
    {"🧩", "sep_preset_utility",      QColor("#2C2F3A"), QColor("#FFD700")},
    // NPCs: burnt-orange/deep-teal, kept distinct from Characters (pink) and
    // Companions (mauve).
    {"🧑", "sep_preset_npcs",         QColor("#F4A261"), QColor("#264653")},
    // Flora: dark green on pale lime, inverted brightness vs the other greens
    // (Immersion/Landscape/Animations/Towns) so plants stay distinct.
    {"🌱", "sep_preset_flora",        QColor("#4A7C2A"), QColor("#DFF5C8")},
    // Visuals: violet on lavender for lighting/shaders/post-fx; distinct from
    // Textures, which is surface art not rendering effects.
    {"👁️", "sep_preset_visuals",      QColor("#E8D5F5"), QColor("#5B2D82")},
    // Blood / gore: bright red on near-black. The red family was already
    // crowded - Armor is pale-on-dark-red, Combat and Overhauls are
    // dark-on-pale - so this goes far darker than any of them to stay
    // distinguishable at a glance. 6.03:1, well clear of the 3:1 bar
    // separator_theme.h enforces.
    {"🩸", "sep_preset_blood_gore",   QColor("#2B0A0A"), QColor("#FF5C5C")},
    // Collectibles: gold on deep wine-plum. The dark-plus-gold shape was
    // already taken twice - Utility (#2C2F3A slate) and Magic only (#3D2952
    // violet) - so this goes wine rather than blue-violet and sits at least 51
    // (sum of the channel differences) from every other dark preset. 8.89:1,
    // well clear of the 3:1 bar separator_theme.h enforces.
    {"🏆", "sep_preset_collectibles", QColor("#4A1030"), QColor("#F2C14E")},
    // Weather: storm grey, near-black slate text. A pale sky blue was tried
    // first and sat 19 from Dungeons' lavender-blue, which is not a
    // difference you can see in a list; pulling the saturation out to a grey
    // puts it 122 from the nearest neighbour and still reads as overcast.
    // 7.38:1.
    {"🌧", "sep_preset_weather",      QColor("#AEB9C6"), QColor("#1B2A36")},
    // Temples: weathered stone violet under pale candlelight. The dark end of
    // the table is crowded, so this was picked for distance rather than for
    // the obvious stone grey - 55 from Cities, its nearest neighbour, where
    // an indigo or a copper green both landed inside 40. 7.61:1.
    {"🏛", "sep_preset_temples",      QColor("#4A3F6B"), QColor("#EFE6CC")},
    // Religion: gilded, dark on a gold ground. Temples above is the building,
    // this is the worship - so they sit apart deliberately rather than as two
    // shades of one colour. Gold as a BACKGROUND is unused, which is why it
    // clears its nearest neighbour (NPCs) by 67 where a crimson or a bronze
    // came within 31 of Collectibles and Interiors. 6.63:1.
    {"🙏", "sep_preset_religion",     QColor("#C8A24A"), QColor("#2E1F06")},
    // Wildlife: hide brown. The natural pair for Flora, and distinct from
    // Monsters / Creatures on purpose - a deer and a dremora are not the same
    // section. Browns were unused, so this clears its nearest neighbour by 85
    // where a moss green and a deep forest came within 72 and 21. The
    // background was darkened from the first pick to earn 6.20:1 rather than
    // 5.09, which cost only distance it had to spare.
    {"🦌", "sep_preset_wildlife",     QColor("#7A4E30"), QColor("#FBEEDC")},
    // Economy: pale on deep verdigris - the colour coin goes, which is also
    // the gap in the table. A plain emerald sat 50 from Monsters / Creatures
    // and both read as "dark green" at a glance; pulling it toward teal puts
    // it 64 from its nearest neighbour. Distinct from Balance, which is
    // difficulty rather than money. 8.29:1.
    {"💰", "sep_preset_economy",      QColor("#0A5247"), QColor("#F0F7E6")},
    // Radio stations: the first preset for one game family only - the Fallout
    // games, where a modlist carries a section of them and nowhere else does.
    // Tuner-dial cyan: the pale cyans were taken (Maps, Gameplay) and the dark
    // teal-slates too (Economy, Cities), but the middle of that range was
    // empty, so it clears its nearest neighbour - Economy - by 62 (the sum of
    // the channel differences), past the 51 the rest of the dark end holds to.
    // 6.49:1, well clear of the 3:1 bar separator_theme.h enforces.
    {"📻", "sep_preset_radio",        QColor("#15616B"), QColor("#EAF7FA"), "fallout"},
};

SeparatorDialog::SeparatorDialog(QWidget *parent, const QString &gameId)
    : QDialog(parent)
    , m_gameId(gameId)
    , m_bgColor(QColor(55, 55, 75))
    , m_fgColor(Qt::white)
{
    setWindowTitle(T("sep_add_title"));
    setMinimumWidth(420);
    setupUI();
}

void SeparatorDialog::setupUI()
{
    auto *layout = new QVBoxLayout(this);
    layout->setSpacing(10);

    // --- Presets ---
    auto *presetsGroup  = new QGroupBox(T("sep_group_presets"));
    auto *presetsLayout = new QVBoxLayout(presetsGroup);

    m_searchEdit = new QLineEdit;
    m_searchEdit->setPlaceholderText(T("sep_search_placeholder"));
    m_searchEdit->setClearButtonEnabled(true);
    presetsLayout->addWidget(m_searchEdit);

    m_presetList = new QListWidget;
    // 140 was set when there were about twenty suggestions; there are
    // forty-one now, and that cap showed six of them. Two categories were
    // reported missing in one afternoon - Audio, which is the FIRST entry,
    // and Interiors, the 27th - because a scroll box that small reads as the
    // whole list rather than a window onto it. Sized by rows, so it keeps
    // pace as the table grows instead of needing this comment again.
    {
        const int row = m_presetList->fontMetrics().height() + 6;
        m_presetList->setMaximumHeight(qMin(14, int(PRESETS.size())) * row);
    }
    m_presetList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_presetList->setContextMenuPolicy(Qt::CustomContextMenu);
    populatePresets();
    presetsLayout->addWidget(m_presetList);
    layout->addWidget(presetsGroup);

    // --- Custom ---
    auto *customGroup = new QGroupBox(T("sep_group_customize"));
    auto *form = new QFormLayout(customGroup);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);

    m_nameEdit = new QLineEdit;
    m_nameEdit->setPlaceholderText(T("sep_placeholder_name"));
    form->addRow(T("sep_label_name"), m_nameEdit);

    m_bgColorBtn = new QPushButton;
    m_bgColorBtn->setFixedHeight(28);
    applyColorToButton(m_bgColorBtn, m_bgColor);
    form->addRow(T("sep_label_bg"), m_bgColorBtn);

    m_fgColorBtn = new QPushButton;
    m_fgColorBtn->setFixedHeight(28);
    applyColorToButton(m_fgColorBtn, m_fgColor);
    form->addRow(T("sep_label_fg"), m_fgColorBtn);

    layout->addWidget(customGroup);

    // --- Live preview ---
    m_previewLabel = new QLabel;
    m_previewLabel->setFixedHeight(38);
    m_previewLabel->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    m_previewLabel->setContentsMargins(12, 0, 8, 0);
    m_previewLabel->setAutoFillBackground(false);
    layout->addWidget(m_previewLabel);
    updatePreview();

    // --- Buttons ---
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);

    connect(m_bgColorBtn,  &QPushButton::clicked,            this, &SeparatorDialog::onChooseBgColor);
    connect(m_fgColorBtn,  &QPushButton::clicked,            this, &SeparatorDialog::onChooseFgColor);
    connect(m_presetList,  &QListWidget::itemClicked,        this, &SeparatorDialog::onPresetClicked);
    connect(m_presetList,  &QListWidget::itemDoubleClicked,  this, &SeparatorDialog::onPresetDoubleClicked);
    connect(m_presetList,  &QListWidget::customContextMenuRequested,
            this, &SeparatorDialog::onPresetContextMenu);
    connect(m_searchEdit,  &QLineEdit::textChanged,          this, &SeparatorDialog::onSearchChanged);
    connect(m_nameEdit,    &QLineEdit::textChanged,          this, &SeparatorDialog::updatePreview);
    connect(buttons,       &QDialogButtonBox::accepted,      this, &QDialog::accept);
    connect(buttons,       &QDialogButtonBox::rejected,      this, &QDialog::reject);
}

void SeparatorDialog::populatePresets()
{
    // Right-click "Remove suggested separator" hides presets. Store hidden keys
    // rather than rewriting PRESETS, so clearing the setting re-enables them.
    const QSet<QString> hidden = [] {
        const QStringList stored = Settings::hiddenSeparatorPresets();
        return QSet<QString>(stored.begin(), stored.end());
    }();

    // No emoji in the AppImage. It ships Qt 6.4, which has no emoji handling
    // and walks at most 255 fallback families, so on a host with hundreds of
    // fonts the bundled emoji font is never reached and 36 of these 40 glyphs
    // draw as an empty box - see the note in main.cpp. A box in front of every
    // category is worse than no glyph at all, and the label is what gets
    // copied into the separator's name, so the box would be saved into the
    // mod list too.
    //
    // The plain build renders them, so it keeps them.
    const bool noGlyphs = !qEnvironmentVariableIsEmpty("APPIMAGE");

    m_presetList->clear();
    QFont bold = m_presetList->font();
    bold.setBold(true);
    for (const auto &p : PRESETS) {
        if (hidden.contains(p.key)) continue;
        // A category only one game family has is offered to that family only.
        // No game id - the dialog opened without a profile - shows none of
        // them, which is the same answer as "not this game".
        if (!p.onlyFor.isEmpty()
            && !m_gameId.startsWith(p.onlyFor, Qt::CaseInsensitive)) continue;
        QString label = noGlyphs ? T(p.key) : p.emoji + "  " + T(p.key);
        auto *item = new QListWidgetItem(label);
        item->setData(Qt::UserRole,     label);
        item->setData(Qt::UserRole + 1, p.key);
        item->setBackground(p.bg);
        item->setForeground(p.fg);
        item->setFont(bold);
        m_presetList->addItem(item);
    }
}

void SeparatorDialog::prefill(const QString &name, const QColor &bg, const QColor &fg)
{
    m_nameEdit->setText(name);
    m_bgColor = bg;
    m_fgColor = fg;
    applyColorToButton(m_bgColorBtn, bg);
    applyColorToButton(m_fgColorBtn, fg);
    updatePreview();
    setWindowTitle(T("sep_edit_title"));
}

void SeparatorDialog::onChooseBgColor()
{
    QColor c = QColorDialog::getColor(m_bgColor, this, T("sep_choose_bg"),
                                      QColorDialog::ShowAlphaChannel);
    if (!c.isValid()) return;
    m_bgColor = c;
    applyColorToButton(m_bgColorBtn, c);
    updatePreview();
}

void SeparatorDialog::onChooseFgColor()
{
    QColor c = QColorDialog::getColor(m_fgColor, this, T("sep_choose_fg"));
    if (!c.isValid()) return;
    m_fgColor = c;
    applyColorToButton(m_fgColorBtn, c);
    updatePreview();
}

void SeparatorDialog::onPresetClicked(QListWidgetItem *item)
{
    m_nameEdit->setText(item->data(Qt::UserRole).toString());
    m_bgColor = item->background().color();
    m_fgColor = item->foreground().color();
    applyColorToButton(m_bgColorBtn, m_bgColor);
    applyColorToButton(m_fgColorBtn, m_fgColor);
    updatePreview();
}

void SeparatorDialog::onPresetDoubleClicked(QListWidgetItem *item)
{
    onPresetClicked(item);
    accept();
}

void SeparatorDialog::onPresetContextMenu(const QPoint &pos)
{
    QListWidgetItem *item = m_presetList->itemAt(pos);
    if (!item) return;
    const QString key = item->data(Qt::UserRole + 1).toString();
    if (key.isEmpty()) return;

    QMenu menu(this);
    QAction *removeAct = menu.addAction(T("sep_remove_preset"));
    if (menu.exec(m_presetList->viewport()->mapToGlobal(pos)) != removeAct)
        return;

    QStringList hidden = Settings::hiddenSeparatorPresets();
    if (!hidden.contains(key)) {
        hidden << key;
        Settings::setHiddenSeparatorPresets(hidden);
    }
    populatePresets();
    onSearchChanged(m_searchEdit->text());
}

void SeparatorDialog::onSearchChanged(const QString &text)
{
    QListWidgetItem *sole = nullptr;
    int visibleCount = 0;
    for (int i = 0; i < m_presetList->count(); ++i) {
        auto *item = m_presetList->item(i);
        bool matches = text.isEmpty() ||
                       item->text().contains(text, Qt::CaseInsensitive);
        item->setHidden(!matches);
        if (matches) { sole = item; ++visibleCount; }
    }
    // Exactly one match: auto-select and apply it.
    if (visibleCount == 1 && sole) {
        m_presetList->setCurrentItem(sole);
        onPresetClicked(sole);
    }
}

void SeparatorDialog::updatePreview()
{
    QString text = m_nameEdit->text().isEmpty()
        ? T("sep_preview_default")
        : m_nameEdit->text();
    m_previewLabel->setStyleSheet(
        QString("background-color: %1; color: %2; font-weight: bold; font-size: 13px;")
            .arg(m_bgColor.name())
            .arg(m_fgColor.name()));
    m_previewLabel->setText("  " + text);
}

void SeparatorDialog::applyColorToButton(QPushButton *btn, const QColor &color)
{
    bool dark = color.lightness() < 128;
    btn->setStyleSheet(
        QString("background-color: %1; color: %2; border: 1px solid #555;")
            .arg(color.name())
            .arg(dark ? "white" : "black"));
    btn->setText(color.name().toUpper());
}

QString SeparatorDialog::separatorName()    const { return m_nameEdit->text(); }
QColor  SeparatorDialog::backgroundColor() const { return m_bgColor; }
QColor  SeparatorDialog::fontColor()        const { return m_fgColor; }
