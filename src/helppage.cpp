#include "helppage.h"
#include "theme.h"
#include <QKeySequence>
#include <QPushButton>
#include <QSplitter>
#include <QTextDocumentFragment>
#include <QVBoxLayout>

static QString key(int k) { return "<b>" + QKeySequence(k).toString(QKeySequence::NativeText).toHtmlEscaped() + "</b>"; }

static QList<HelpTopic> written()
{
    const QString quick = key(int(Qt::CTRL) | int(Qt::SHIFT) | Qt::Key_S), palette = key(int(Qt::CTRL) | int(Qt::SHIFT) | Qt::Key_P);
    const QString undo = key(int(Qt::CTRL) | Qt::Key_Z), go = key(int(Qt::CTRL) | Qt::Key_P);
    return {
        {"Getting started", QString(R"(
<p>Tern shows what changed in a Git project and helps you save, undo and combine those changes.</p>
<h3>Find your way around</h3>
<ul>
<li><b>Top bar:</b> open a project, pick a branch, fetch, pull, push and make a save point.</li>
<li><b>Left sidebar:</b> Files, Changes, History and Timeline.</li>
<li><b>Middle:</b> the file you are looking at, in tabs.</li>
</ul>
<h3>Your first five minutes</h3>
<ol>
<li>Click <b>Open…</b> and choose a folder that is a Git project.</li>
<li>Open <b>Changes</b> to see which files differ from your last commit.</li>
<li>Click a file to see its changes.</li>
<li>Click <b>Stage file</b> for what you want to commit, or <b>Stage all</b>.</li>
<li>Write a message and click <b>Commit</b>.</li>
</ol>
<p>Not sure where something is? Press %1 and type what you want to do.</p>)").arg(palette)},
        {"The Timeline: going back", QString(R"(
<p>While Tern is open, it remembers your project as you work. Whenever files change and then settle for a few seconds, Tern saves that moment by itself. You do not have to remember anything.</p>
<h3>When an AI edit goes wrong</h3>
<ol>
<li>Open <b>Timeline</b>. Each entry is named after the files that changed in that step.</li>
<li>Click the moment you want. Below it you see every file that has changed since, including files that were added.</li>
<li>Click <b>Go back to here</b>. Every file returns to how it was then.</li>
</ol>
<p>Changed your mind? Click <b>Undo</b>. Going back never loses anything: the state you left is on the timeline too.</p>
<p>To bring back a single file, click it in the list and choose <b>Bring this file back</b>.</p>
<h3>Marking a moment</h3>
<p>Before trying something risky, click <b>Save point</b> or press %1. Under Timeline you can also say what you are about to try. Moments you mark yourself are kept until you delete them. Automatic ones are tidied away after 14 days, or once there are more than 300.</p>
<h3>What the dots mean</h3>
<ul>
<li>Small and grey: saved by Tern.</li>
<li>Coral: marked by you.</li>
<li>Teal: you made a commit.</li>
</ul>)").arg(quick)},
        {"What the Timeline does not save", R"(
<ul>
<li><b>Ignored files.</b> Anything Git ignores, such as <code>.env</code> or build output, is not saved or brought back.</li>
<li><b>Changes made while Tern is closed.</b> It saves the state it finds when you open it again.</li>
<li><b>Moments a few seconds apart.</b> Quick edits in a row become one step. Make a save point when an exact moment matters.</li>
<li><b>Very large files.</b> Saving by itself pauses when a changed file is over 20 MB. The first line of the Timeline tells you so. Usually such a file belongs in <code>.gitignore</code>.</li>
</ul>
<p>The timeline stays in this project folder on this computer. It is not a backup.</p>)"},
        {"Save point or commit?", R"(
<table cellpadding="6" cellspacing="0">
<tr><th></th><th align="left">Commit</th><th align="left">Save point</th></tr>
<tr><td><b>Use it for</b></td><td>Finished work you want to share</td><td>A moment you may want to return to</td></tr>
<tr><td><b>Saves</b></td><td>Only what you staged</td><td>All files except ignored ones</td></tr>
<tr><td><b>Goes on your branch</b></td><td>Yes</td><td>No, so it never clutters your history</td></tr>
<tr><td><b>Find it in</b></td><td>History</td><td>Timeline</td></tr>
<tr><td><b>Shared by Push</b></td><td>Yes</td><td>No</td></tr>
</table>
<p>To turn a moment into a branch, right-click it and choose <b>New branch from here…</b></p>)"},
        {"Seeing what changed", QString(R"(
<p>Use the buttons above a file to switch views:</p>
<ul>
<li><b>Edit:</b> change the file itself.</li>
<li><b>Whole file:</b> the full file with its changes marked in place.</li>
<li><b>Side by side:</b> before on the left, after on the right.</li>
<li><b>Hunks:</b> only the changed parts, with a few lines around them.</li>
<li><b>Blame:</b> who last changed each line. Click a name to open that commit.</li>
</ul>
<h3>What the marks mean</h3>
<p><span style="color:%1"><b>+</b></span> added line &nbsp; <span style="color:%2"><b>-</b></span> removed line &nbsp; <span style="color:%3"><b>~</b></span> changed line, shown before and after</p>
<p>The strip on the right edge shows where the changes are. Click it to jump there, or press %4 and %5 to step through them.</p>)")
            .arg(theme::addFg.name(), theme::delFg.name(), theme::amber.name(), key(Qt::Key_F7), key(int(Qt::SHIFT) | Qt::Key_F7))},
        {"Staging and committing", R"(
<p>Staging means choosing what goes into the next commit. You can choose as much or as little as you like:</p>
<ul>
<li><b>A whole file:</b> click <b>Stage file</b>, or double-click it under Changes.</li>
<li><b>One change:</b> click the <b>Stage</b> button beside it.</li>
<li><b>A few lines:</b> click or drag over them, then press Enter.</li>
</ul>
<p>Staged files move to their own list. Open one there to unstage it, or part of it.</p>
<p><b>Amend last commit</b> adds the staged changes to your previous commit. Avoid it once that commit has been pushed.</p>
<p><b>Discard</b> throws a change away and always asks first. New files go to the Trash. Other discarded changes can be brought back with <b>Undo</b> or from the Timeline.</p>)"},
        {"Branches", R"(
<p>Click the branch name in the top bar to see every branch and tag. Click one to:</p>
<ul>
<li><b>Switch</b> to it.</li>
<li><b>Merge</b> it into your current branch.</li>
<li><b>Rebase</b> your current branch onto it, which replays your commits on top.</li>
<li>Start a <b>new branch</b> from it, or compare it with your files.</li>
</ul>
<p>If Git refuses to switch because of unfinished changes, commit them first or use <b>Stash all changes…</b> from the command list. Stashes appear at the end of the <b>Timeline</b>; right-click one to bring it back.</p>)"},
        {"Merging and conflicts", QString(R"(
<p>A conflict happens when both sides changed the same lines. The file appears under <b>Conflicts</b> in Changes. Click it to open the merge editor.</p>
<ul>
<li><b>Left:</b> your version.</li>
<li><b>Middle:</b> the result. You can type in it.</li>
<li><b>Right:</b> their version.</li>
</ul>
<ol>
<li>Click <b>Auto merge</b>. Every change that does not conflict is brought in.</li>
<li>For each conflict, click the arrow to take that side or the cross to skip it. Take both arrows to keep both.</li>
<li>Click <b>Finish merge</b>.</li>
<li>When no conflicts are left, click <b>Continue</b> in the bar at the top.</li>
</ol>
<p>%1 undoes a step. <b>Abort…</b> cancels the whole merge and returns your files to how they were.</p>
<p>During a rebase the sides are swapped: the left is the branch you are moving onto, and the right is your own commit.</p>)").arg(undo)},
        {"Fetch, pull and push", R"(
<ul>
<li><b>Fetch</b> checks for new commits without changing your files.</li>
<li><b>Pull</b> brings those commits into your branch.</li>
<li><b>Push</b> sends your commits to the remote.</li>
</ul>
<p>Next to the branch name, <b>ahead 2</b> means two commits to push and <b>behind 1</b> means one to pull.</p>
<p><b>If a push is rejected,</b> pull first, then push again. Tern never forces a push, so a branch you rebased after pushing must be force-pushed from a terminal.</p>
<p><b>If signing in fails,</b> run <code>git fetch</code> once in a terminal. Tern uses the sign-in that Git has saved.</p>)"},
        {"History and search", QString(R"(
<p>Under <b>History</b>, each dot is a commit and the lines show how branches split and joined. Click a commit to see its files. Right-click it to tag it, start a branch, cherry-pick or revert it.</p>
<h3>Search</h3>
<p>Type in the box and press Enter:</p>
<ul>
<li><code>login</code> finds commit messages with that word.</li>
<li><code>author:sam</code> finds commits by that person.</li>
<li><code>code:total(</code> finds commits that added or removed that text.</li>
<li><code>file:src/app.ts</code> follows one file, even through renames.</li>
</ul>
<p>Clear the box to see everything again. To open a file by name, press %1.</p>)").arg(go)},
    };
}

HelpPage::HelpPage(const QList<std::pair<QString, QString>> &shortcuts, QWidget *parent)
    : QWidget(parent), m_topics(written()), m_search(new QLineEdit), m_list(new QListWidget), m_text(new QTextBrowser)
{
    QString rows;
    for (const auto &[what, keys] : shortcuts)
        rows += "<tr><td>" + what.toHtmlEscaped() + "</td><td><b>" + keys.toHtmlEscaped() + "</b></td></tr>";
    m_topics.append({"About Tern", QString(R"(
<p>Tern %1, a small Git client that lets you go back.</p>
<p>Tern is free software under the <b>GNU General Public License, version 3</b>. You may use, study, share and change it. If you share a changed version, share its source under the same licence. It comes with no warranty.</p>
<p>Source code and new versions: <code>github.com/RushilSethi/tern-git-tool</code></p>
<p>Tern has no accounts and collects nothing. It goes online when Git does, such as when you fetch or push, and to GitHub when you check for updates.</p>
<p>Built with Qt %2, used under the GNU LGPL, version 3.</p>)").arg(TERN_VERSION, qVersion())});
    m_topics.append(HelpTopic{"Updating Tern", R"(
<p>Click <b>Check for updates</b> below this list. If there is a newer version, choose <b>Update now</b>. Tern downloads it, checks that it arrived undamaged and installs it over the old one, so there is nothing to uninstall.</p>
<p>Your settings, projects and save points are kept. If something goes wrong, the old version stays.</p>
<p>On Linux you may be asked for your password. On a Chromebook you are not.</p>
<p>Turn on <b>Check when Tern starts</b> to be told about new versions. It is off until you choose it.</p>)"});
    m_topics.append({"Keyboard shortcuts", "<table cellpadding='6' cellspacing='0'>" + rows + "</table>"});

    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    auto *split = new QSplitter;
    v->addWidget(split);
    auto *side = new QWidget;
    auto *sv = new QVBoxLayout(side);
    sv->setContentsMargins(8, 8, 8, 8);
    m_search->setObjectName("helpSearch");
    m_search->setPlaceholderText(tr("Search help"));
    m_search->setClearButtonEnabled(true);
    m_list->setObjectName("helpTopics");
    sv->addWidget(m_search);
    sv->addWidget(m_list, 1);
    auto *update = new QPushButton(tr("Check for updates"));
    update->setObjectName("checkUpdates");
    connect(update, &QPushButton::clicked, this, &HelpPage::updateRequested);
    sv->addWidget(update);
    m_onStart = new QCheckBox(tr("Check when Tern starts"));
    m_onStart->setObjectName("checkOnStart");
    connect(m_onStart, &QCheckBox::toggled, this, &HelpPage::checkOnStartChanged);
    sv->addWidget(m_onStart);
    split->addWidget(side);
    split->addWidget(m_text);
    split->setSizes({230, 700});
    split->setStretchFactor(1, 1);

    m_text->setObjectName("helpText");
    m_text->setFrameShape(QFrame::NoFrame);
    m_text->setOpenLinks(false);
    m_text->document()->setDocumentMargin(24);
    m_text->document()->setDefaultStyleSheet(QString("h2{color:%1} h3{color:%2} code{color:%3}")
        .arg(theme::coral.name(), theme::text.name(), theme::addFg.name()));
    for (const HelpTopic &t : m_topics)
        m_list->addItem(t.title);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int i) {
        if (i >= 0) m_text->setHtml("<h2>" + m_topics[i].title + "</h2>" + m_topics[i].html);
    });
    connect(m_search, &QLineEdit::textChanged, this, &HelpPage::filter);
    m_list->setCurrentRow(0);
}

void HelpPage::filter(const QString &query)
{
    int first = -1;
    for (int i = 0; i < m_topics.size(); ++i) {
        const QString text = m_topics[i].title + ' ' + QTextDocumentFragment::fromHtml(m_topics[i].html).toPlainText();
        bool hit = true;
        for (const QString &word : query.split(' ', Qt::SkipEmptyParts))
            hit &= text.contains(word, Qt::CaseInsensitive);
        m_list->item(i)->setHidden(!hit);
        if (hit && first < 0) first = i;
    }
    if (first < 0)
        m_text->setHtml(tr("<p>Nothing found. Try a different word.</p>"));
    m_list->setCurrentRow(m_list->currentRow() >= 0 && !m_list->currentItem()->isHidden() ? m_list->currentRow() : first);
}
