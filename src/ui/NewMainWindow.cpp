#include "ui_NewMainWindow.h"

#include <QtWidgets>
#include <QFileInfo>

#include <KPluginMetaData>
#include <KCModuleLoader>
#include <KCModuleData>
#include <KService>

#include <AeroQt/insetwindow.h>
#include <AeroQt/page.h>
#include <AeroQt/actionpgph.h>
#include <AeroQt/util/scopefn.h>
#include <AeroQt/util/deepbind.h>

#include <kitemviews/extras/easyitemlistwidget.h>
#include <kitemviews/extras/kitemmodeladapter.h>

#include "NewMainWindow.h"
#include "CategPage.h"
#include "KCMPage.h"

#include "all_pages.h"
#include "settingscfg.h"

NewMainWindow::NewMainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::NewMainWindow)
{
    ui->setupUi(this);
    Aero::makeInsetWindow(this, centralWidget(), ui->header);

    m_br = new Aero::Browser("/", this);

    // Header

    qobject_cast<QBoxLayout *>(ui->header->layout())->insertWidget(0, m_br->navButtons());
    qobject_cast<QBoxLayout *>(ui->header->layout())->insertWidget(1, m_br->addressBar());
    ui->scrollArea->setWidget(m_br->pageFrame() + also {
        it->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    });

    // Sidebar

    ui->sb->setFadeInText(true);
    ui->sb->setFadeOutText(true);

    ui->splitter->setStretchFactor(0, 0);
    ui->splitter->setStretchFactor(1, 1);
    ui->splitter->setSizes(QList<int>{1, 10000});

    QActionGroup *prevGrp = nullptr;

    connect(m_br, &Aero::Browser::pageChanged, [=]() mutable {
        qDebug()<<m_br->path();

        ui->sb->clear();

        ui->sb->setVisible(
            qobject_cast<CategPage *>(m_br->page()) == nullptr
        );

        // Add sidebar actions for pages within same folder

        if (ui->sb->isVisible()) {
            auto *grp = prevGrp = new QActionGroup(m_br->page()) + also {
                it->setExclusive(true);
            };

            for (QAction *sibling: m_br->children(m_br->path() + let { return it.left(it.lastIndexOf("/")); })) {
                grp->addAction(sibling);
                sibling->setChecked(sibling == m_br->actionForPath(m_br->path()));

                ui->sb->addAction(sibling);
            }
        }

        // Add suggested actions

        if (auto *pg = qobject_cast<PageBase *>(m_br->page())) {
            for (auto *act: pg->sidebarLinks())
                if (act)
                    ui->sb->addAction(act);

            for (auto *act: pg->sidebarSeeAlso())
                if (act)
                    ui->sb->addSeeAlso(act);
        }
    });

    //

    makePages();
    makeActions();

    // Search page

    bind_prop(ui->search, "text", ui->searchStack, "currentIndex", &QLineEdit::textChanged, true, [](QVariant v_text) {
        return v_text.toString().length() > 0 ? 1 : 0;
    });

    auto *allPages = new QStandardItemModel(this);

    for (auto path: m_br->allPaths()) {
        auto *act = m_br->actionForPath(path);
        allPages->appendRow(new QStandardItem + also {
            it->setText(act->text());
            it->setData(act->icon().pixmap(QSize(256, 256)), Qt::DecorationRole);
            it->setToolTip(act->toolTip() == act->text().replace("&", "") ? QString() : act->toolTip());
            it->setData(QVariant::fromValue(act), Qt::UserRole);
        });
    }

    auto *filterKeyword = new QSortFilterProxyModel(this) + also {
        it->setSourceModel(allPages);
        it->setFilterRole(Qt::ToolTipRole);
        it->setFilterCaseSensitivity(Qt::CaseInsensitive);

        bind_prop(ui->search, "text", it, "filterRegularExpression", &QLineEdit::textChanged, true, [](QVariant v_text) -> QVariant {
            return QRegularExpression(
                v_text.toString().isEmpty() ? ".*" : QRegularExpression::escape(v_text.toString()),
                QRegularExpression::CaseInsensitiveOption
            );
        });
    };

    auto *adapter = new KItemModelAdapter(filterKeyword, {
       {"text", 0, Qt::DisplayRole},
       {"iconPixmap", 0, Qt::DecorationRole},
       {"toolTip", 0, Qt::ToolTipRole},
       {"targetAction", 0, Qt::UserRole}
    }, this);

    auto *searchView = new EasyItemListWidget(adapter, this) + also {
        it->setCanScrollZoom(false);
        it->setZoomState(32, KStandardItemListView::CompactLayout);

        it->view()->setVisibleRoles({"text", "toolTip"});
        it->controller()->setSelectionBehavior(KItemListController::SingleSelection);
        it->setFrameShape(QFrame::NoFrame);
    };
    ui->searchStack->addWidget(searchView);

    connect(searchView->controller(), &KItemListController::itemActivated, [=](int index) {
        adapter->data(index)["targetAction"].value<QAction *>()->trigger();
    });
    connect(m_br, &Aero::Browser::pageChanged, [=]() {
        ui->search->clear();
    });

    // Settings

    connect(qApp, &QCoreApplication::aboutToQuit, [=]() {
        SettingsCfg::self()->save();
    });

    connect(SettingsCfg::self(), &SettingsCfg::iconViewChanged, [=]() {     // Reload page instantly to display icon view mode
        m_br->reload();
    });
}

NewMainWindow::~NewMainWindow()
{
    delete ui;
}

void NewMainWindow::makePages()
{
    /* Creation process:
     * QList<KCM> (where categ = "...") -> [Page("/<category>/<kcmName>")] -> HomePage([SubPage(searchPrefix="/<category>/")])
     */

#define ADD_PAGE(PageClassName)  \
    {     \
        m_nativePages += m_br->addPage(PageClassName::path, [=](auto args) -> QWidget* { return new PageClassName(m_br, nullptr); }) + also {   \
            it->setText(#PageClassName);  \
            it->setCheckable(true);  \
            PageClassName::initAction(it);  \
        };          \
    }

    FOREACH_PAGE_CLASS(ADD_PAGE);
#undef ADD_PAGE

    populateKcms();     // Makes homepage too

    // Pages that are actually actions:

    connect(m_br, &Aero::Browser::pageNotFound, [=](QString path, QMap<QString, QString> args) {
        // if (path == "/install" && args.contains("id")) {
        //     auto *wiz = new InstallWizard(m_inst) + also {
        //         it->setInstallId(args["id"]);
        //     };

        //     wiz->show();
        // }
    });
}

void NewMainWindow::makeActions()
{
    connect(ui->aQuit, &QAction::triggered, [=]() {
        qApp->quit();
    });

    // Shell commands

    auto runShell = [=](QStringList args) {
        if (!QProcess::startDetached(args.first(), args.mid(1)))
            QMessageBox::critical(this, "Error", QString("Error running the following command:\n\n") + args.join(" "));
    };

    connect(ui->aDevMgmt, &QAction::triggered, [=]() {
        runShell({"devmgmt"});
    });

    connect(ui->aGetWidgets, &QAction::triggered, [=]() {
        runShell({"knewstuff-dialog6", "/usr/share/knsrcfiles/plasmoids.knsrc"});
    });

    connect(ui->aWidgetExplorer, &QAction::triggered, [=]() {
        runShell({"qdbus6", "org.kde.plasmashell", "/PlasmaShell", "org.kde.PlasmaShell.toggleWidgetExplorer"});
    });
}

void NewMainWindow::populateKcms()  // Call this only _after_ native pages are added
{
    QList<KPluginMetaData> plugins;

    // 1. Discover all plasma/kcms paths dynamically from Qt search paths
    QStringList kcmSearchPaths;
    for (const QString &libPath : QCoreApplication::libraryPaths()) {
        QDir kcmDir(libPath + QStringLiteral("/plasma/kcms"));
        if (kcmDir.exists()) {
            kcmSearchPaths << kcmDir.absolutePath();
        }
    }

    // 2. Load top-level and subfolder plugins (systemsettings, kinfocenter, etc.)
    for (const QString &basePath : kcmSearchPaths) {
        plugins += KPluginMetaData::findPlugins(basePath);

        QDirIterator it(basePath, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            plugins += KPluginMetaData::findPlugins(it.next());
        }
    }

    m_goHome = CategPage::registerRoot(m_br, plugins);
    ui->sb->setHomeAction(m_goHome);
    addAction(m_goHome);

    qDebug()<<m_br->allPaths();
}
