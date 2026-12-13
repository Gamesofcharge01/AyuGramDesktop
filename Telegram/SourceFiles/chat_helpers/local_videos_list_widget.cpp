/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "chat_helpers/local_videos_list_widget.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "ayu/utils/telegram_helpers.h"
#include "core/file_utilities.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "settings.h"
#include "storage/localimageloader.h"
#include "storage/storage_media_prepare.h"
#include "ui/chat/attach/attach_prepare.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h" // sendMediaPreviewSize.
#include "styles/style_basic.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

#include <algorithm>
#include <memory>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>

namespace ChatHelpers {
namespace {

constexpr auto kPaddingTop = 8;
constexpr auto kPaddingBottom = 8;
constexpr auto kPaddingLeft = 12;
constexpr auto kRowHeight = 44;
constexpr auto kIconSize = 32;

class LocalVideosFooter final : public TabbedSelector::InnerFooter {
public:
	LocalVideosFooter(
		QWidget *parent,
		const style::EmojiPan &st,
		Fn<void()> chosen)
	: InnerFooter(parent, st)
	, _add(std::make_unique<Ui::RoundButton>(
		this,
		tr::lng_local_videos_add(),
		st::defaultActiveButton)) {
		_add->setClickedCallback(std::move(chosen));
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		_add->setFullWidth(width());
		_add->moveToLeft(0, 0);
	}

private:
	std::unique_ptr<Ui::RoundButton> _add;

};

} // namespace

LocalVideosListWidget::LocalVideosListWidget(
	QWidget *parent,
	LocalVideosListDescriptor &&descriptor)
: TabbedSelector::Inner(
	parent,
	*descriptor.st,
	descriptor.show,
	std::move(descriptor.paused))
, _show(std::move(descriptor.show)) {
	refreshRecent();
}

QString LocalVideosListWidget::videosPath() const {
	return VideosPath();
}

bool LocalVideosListWidget::ensureFolder() {
	if (!_folderMissing) {
		return true;
	}
	if (QDir().mkpath(videosPath())) {
		_folderMissing = false;
		return true;
	}
	return false;
}

void LocalVideosListWidget::scanFolder() {
	_entries.clear();
	auto dir = QDir(videosPath());
	dir.setNameFilters({ u"*.mp4"_q, u"*.webm"_q, u"*.mov"_q });
	dir.setSorting(QDir::Name | QDir::IgnoreCase);
	for (const auto &info : dir.entryInfoList()) {
		_entries.push_back({ info.absoluteFilePath(), info.fileName() });
	}
}

void LocalVideosListWidget::refreshRecent() {
	_folderMissing = !QDir(videosPath()).exists();
	if (!_folderMissing) {
		scanFolder();
	}
	update();
	resizeToWidth(width());
}

void LocalVideosListWidget::clearSelection() {
	if (_hovered >= 0) {
		_hovered = -1;
		update();
	}
}

object_ptr<TabbedSelector::InnerFooter> LocalVideosListWidget::createFooter() {
	return object_ptr<LocalVideosFooter>(this, st(), [=] {
		addFilesFromDialog();
	});
}

TabbedSelector::InnerFooter *LocalVideosListWidget::getFooter() const {
	return nullptr;
}

int LocalVideosListWidget::countDesiredHeight(int newWidth) {
	return kPaddingTop + int(_entries.size()) * kRowHeight + kPaddingBottom;
}

int LocalVideosListWidget::rowAt(const QPoint &point) const {
	if (point.y() < kPaddingTop) {
		return -1;
	}
	const auto row = (point.y() - kPaddingTop) / kRowHeight;
	return (row >= 0 && row < int(_entries.size())) ? row : -1;
}

void LocalVideosListWidget::paintEvent(QPaintEvent *e) {
	Painter p(this);
	const auto clip = e->rect();
	p.fillRect(clip, st::windowBg);

	if (_folderMissing || _entries.empty()) {
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		p.drawText(rect(), Qt::AlignCenter, tr::lng_local_videos_empty(tr::now));
		return;
	}

	for (auto i = 0; i < int(_entries.size()); ++i) {
		const auto top = kPaddingTop + i * kRowHeight;
		const auto rowRect = QRect(0, top, width(), kRowHeight);
		if (!rowRect.intersects(clip)) {
			continue;
		}
		if (i == _hovered) {
			p.fillRect(rowRect, st::windowBgOver);
		}
		const auto &entry = _entries[i];
		const auto iconRect = QRect(
			kPaddingLeft,
			top + (kRowHeight - kIconSize) / 2,
			kIconSize,
			kIconSize);
		p.fillRect(iconRect, st::windowBoldFg);
		p.setPen(st::windowFg);
		p.setFont(st::normalFont);
		const auto textRect = QRect(
			kPaddingLeft + kIconSize + 10,
			top,
			std::max(width() - (kPaddingLeft + kIconSize + 10 + kPaddingLeft), 1),
			kRowHeight);
		p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, entry.name);
	}
}

void LocalVideosListWidget::mouseMoveEvent(QMouseEvent *e) {
	const auto row = rowAt(e->pos());
	if (row != _hovered) {
		_hovered = row;
		update();
	}
	setCursor(row >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void LocalVideosListWidget::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	const auto row = rowAt(e->pos());
	if (row < 0) {
		return;
	}
	sendVideo(_entries[row].path);
}

void LocalVideosListWidget::leaveEventHook(QEvent *e) {
	_hovered = -1;
	setCursor(Qt::ArrowCursor);
	update();
}

void LocalVideosListWidget::addFilesFromDialog() {
	const auto filter = u"Video files (*.mp4 *.webm *.mov)"_q;
	FileDialog::GetOpenPaths(
		this,
		tr::lng_choose_files(tr::now),
		filter,
		crl::guard(this, [=](FileDialog::OpenResult &&result) {
			if (!ensureFolder() || result.paths.isEmpty()) {
				return;
			}
			const auto dir = videosPath();
			for (const auto &path : result.paths) {
				const auto target = UniqueCopyPath(dir, path);
				QFile::copy(path, target);
			}
			refreshRecent();
		}));
}

void LocalVideosListWidget::sendVideo(const QString &path) {
	const auto controller = _show->resolveWindow();
	if (!controller) {
		return;
	}
	const auto peer = controller->activeChatCurrent().peer();
	if (!peer) {
		return;
	}
	const auto session = &peer->session();
	auto list = Storage::PrepareMediaList(
		QStringList{ path },
		st::sendMediaPreviewSize,
		session->user()->isPremium());
	if (list.error != Ui::PreparedList::Error::None) {
		return;
	}
	auto action = Api::SendAction(peer->owner().history(peer), {});
	session->api().sendFiles(
		std::move(list),
		SendMediaType::Photo,
		nullptr,
		std::move(action));
}

} // namespace ChatHelpers
