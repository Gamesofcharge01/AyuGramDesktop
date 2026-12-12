/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "chat_helpers/local_videos_list_widget.h"

#include "api/api_common.h"
#include "apiwrap.h"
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
#include "window/window_session_controller.h"
#include "styles/style_boxes.h" // sendMediaPreviewSize.
#include "styles/style_basic.h"
#include "styles/style_window.h"

#include <algorithm>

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

QString uniqueCopyPath(const QString &dir, const QString &source) {
	const auto info = QFileInfo(source);
	const auto base = info.completeBaseName();
	const auto ext = info.suffix();
	const auto make = [&](int index) {
		const auto suffix = ext.isEmpty() ? QString() : '.' + ext;
		return (index == 0)
			? dir + '/' + base + suffix
			: dir + '/' + base + '_' + QString::number(index) + suffix;
	};
	auto index = 0;
	auto candidate = make(index);
	while (QFileInfo::exists(candidate)) {
		candidate = make(++index);
	}
	return candidate;
}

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
	return cWorkingDir() + u"tdata/custom_videos"_q;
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
	return nullptr;
}

TabbedSelector::InnerFooter *LocalVideosListWidget::getFooter() const {
	return nullptr;
}

int LocalVideosListWidget::countDesiredHeight(int newWidth) {
	const auto rows = int(_entries.size()) + 1;
	return kPaddingTop + rows * kRowHeight + kPaddingBottom;
}

int LocalVideosListWidget::rowAt(const QPoint &point) const {
	if (point.y() < kPaddingTop) {
		return -1;
	}
	const auto row = (point.y() - kPaddingTop) / kRowHeight;
	const auto rows = int(_entries.size()) + 1;
	return (row >= 0 && row < rows) ? row : -1;
}

void LocalVideosListWidget::paintEvent(QPaintEvent *e) {
	Painter p(this);
	const auto clip = e->rect();
	p.fillRect(clip, st::windowBg);

	const auto rows = int(_entries.size()) + 1;

	if (_folderMissing || rows == 1) {
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		p.drawText(rect(), Qt::AlignCenter, tr::lng_local_videos_empty(tr::now));
		return;
	}

	for (auto i = 0; i < rows; ++i) {
		const auto top = kPaddingTop + i * kRowHeight;
		const auto rowRect = QRect(0, top, width(), kRowHeight);
		if (!rowRect.intersects(clip)) {
			continue;
		}
		if (i == _hovered) {
			p.fillRect(rowRect, st::windowBgOver);
		}
		if (i == 0) {
			p.setPen(st::windowFg);
			p.setFont(st::semiboldFont);
			p.drawText(rowRect, Qt::AlignVCenter | Qt::AlignLeft, tr::lng_local_videos_add(tr::now));
		} else {
			const auto &entry = _entries[i - 1];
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
	if (row == 0) {
		addFilesFromDialog();
	} else if (row - 1 < int(_entries.size())) {
		sendVideo(_entries[row - 1].path);
	}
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
				const auto target = uniqueCopyPath(dir, path);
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
