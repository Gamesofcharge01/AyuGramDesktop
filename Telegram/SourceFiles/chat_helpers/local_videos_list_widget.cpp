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
#include "base/unique_qptr.h"
#include "core/file_utilities.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "ffmpeg/ffmpeg_frame_generator.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "settings.h"
#include "storage/localimageloader.h"
#include "storage/storage_media_prepare.h"
#include "ui/chat/attach/attach_prepare.h"
#include "ui/painter.h"
#include "ui/style/style_core.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h" // sendMediaPreviewSize.
#include "styles/style_basic.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

#include <crl/crl.h>

#include <algorithm>
#include <memory>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QPainter>

namespace ChatHelpers {
namespace {

constexpr auto kPaddingTop = 8;
constexpr auto kPaddingBottom = 8;
constexpr auto kPaddingLeft = 12;
constexpr auto kRowHeight = 44;
constexpr auto kIconSize = 32;
constexpr auto kThumbSize = 64;
constexpr auto kDeleteButtonSize = 20;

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
		const auto path = info.absoluteFilePath();
		_entries.push_back({ path, info.fileName() });
		if (!_thumbnails.contains(path)) {
			generateThumbnail(path);
		}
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
		const auto it = _thumbnails.find(entry.path);
		if (it != _thumbnails.end()) {
			p.drawImage(iconRect, it->second);
		} else {
			p.fillRect(iconRect, st::windowBgOver);
		}
		p.setPen(st::windowFg);
		p.setFont(st::normalFont);
		const auto textRect = QRect(
			kPaddingLeft + kIconSize + 10,
			top,
			std::max(width() - (kPaddingLeft + kIconSize + 10 + kPaddingLeft + kDeleteButtonSize), 1),
			kRowHeight);
		p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, entry.name);

		const auto deleteRect = deleteButtonRect(i, top);
		if (i == _deleteHovered) {
			p.fillRect(deleteRect, st::windowBgOver);
		}
		st::menuIconDelete.paint(
			p,
			deleteRect.topLeft(),
			width());
	}
}

void LocalVideosListWidget::mouseMoveEvent(QMouseEvent *e) {
	const auto row = rowAt(e->pos());
	if (row != _hovered) {
		_hovered = row;
		update();
	}
	auto deleteHovered = -1;
	if (deleteButtonAt(e->pos(), &deleteHovered)) {
		setCursor(Qt::PointingHandCursor);
	} else {
		setCursor(row >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
	}
	if (deleteHovered != _deleteHovered) {
		_deleteHovered = deleteHovered;
		update();
	}
}

void LocalVideosListWidget::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	auto deleteIndex = -1;
	if (deleteButtonAt(e->pos(), &deleteIndex)) {
		deleteVideo(deleteIndex);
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
	_deleteHovered = -1;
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

void LocalVideosListWidget::deleteVideo(int index) {
	if (index < 0 || index >= int(_entries.size())) {
		return;
	}
	const auto &entry = _entries[index];
	QFile::remove(entry.path);
	_thumbnails.erase(entry.path);
	_loadingThumbnails.erase(entry.path);
	scanFolder();
	update();
}

QRect LocalVideosListWidget::deleteButtonRect(int index, int rowTop) const {
	return QRect(
		width() - kPaddingLeft - kDeleteButtonSize,
		rowTop + (kRowHeight - kDeleteButtonSize) / 2,
		kDeleteButtonSize,
		kDeleteButtonSize);
}

bool LocalVideosListWidget::deleteButtonAt(
		const QPoint &point,
		int *index) const {
	const auto row = rowAt(point);
	if (row < 0) {
		return false;
	}
	const auto top = kPaddingTop + row * kRowHeight;
	if (deleteButtonRect(row, top).contains(point)) {
		*index = row;
		return true;
	}
	return false;
}

void LocalVideosListWidget::generateThumbnail(const QString &path) {
	if (!_loadingThumbnails.insert(path).second) {
		return;
	}
	const auto dpr = style::DevicePixelRatio();
	const auto size = kThumbSize * dpr;
	crl::async([=] {
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) {
			return;
		}
		const auto bytes = file.readAll();
		if (bytes.isEmpty()) {
			return;
		}
		auto generator = std::make_unique<FFmpeg::FrameGenerator>(bytes);
		auto frame = generator->renderNext(
			{},
			QSize(size, size),
			Qt::KeepAspectRatio);
		auto image = std::move(frame.image);
		if (image.isNull()) {
			return;
		}
		const auto scaled = image.scaled(
			QSize(size, size),
			Qt::KeepAspectRatio,
			Qt::SmoothTransformation);
		QImage result(size, size, QImage::Format_ARGB32_Premultiplied);
		result.fill(Qt::transparent);
		{
			QPainter p(&result);
			p.drawImage(
				QPoint((size - scaled.width()) / 2, (size - scaled.height()) / 2),
				scaled);
		}
		result.setDevicePixelRatio(dpr);
		crl::on_main(this, [=, image = std::move(result)]() mutable {
			_thumbnails[path] = std::move(image);
			_loadingThumbnails.erase(path);
			update();
		});
	});
}

void LocalVideosListWidget::contextMenuEvent(QContextMenuEvent *e) {
	const auto index = rowAt(e->pos());
	if (index < 0) {
		return;
	}
	auto menu = base::make_unique_q<Ui::PopupMenu>(this);
	menu->addAction(
		tr::lng_local_videos_delete(tr::now),
		[=] { deleteVideo(index); },
		&st::menuIconDelete);
	menu->popup(e->globalPos());
}

} // namespace ChatHelpers
