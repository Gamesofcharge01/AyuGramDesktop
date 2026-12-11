/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "chat_helpers/tabbed_selector.h"
#include "base/object_ptr.h"

#include <vector>

namespace style {
struct EmojiPan;
} // namespace style

namespace ChatHelpers {

class Show;

struct LocalVideosListDescriptor {
	std::shared_ptr<Show> show;
	Fn<bool()> paused;
	const style::EmojiPan *st = nullptr;
};

class LocalVideosListWidget final : public TabbedSelector::Inner {
public:
	LocalVideosListWidget(
		QWidget *parent,
		LocalVideosListDescriptor &&descriptor);

	void refreshRecent() override;
	void clearSelection() override;
	object_ptr<TabbedSelector::InnerFooter> createFooter() override;

protected:
	void paintEvent(QPaintEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;

	TabbedSelector::InnerFooter *getFooter() const override;
	int countDesiredHeight(int newWidth) override;

private:
	struct Entry {
		QString path;
		QString name;
	};

	QString videosPath() const;
	bool ensureFolder();
	void scanFolder();
	void addFilesFromDialog();
	void sendVideo(const QString &path);
	int rowAt(const QPoint &point) const;

	const std::shared_ptr<Show> _show;
	std::vector<Entry> _entries;
	int _hovered = -1;
	bool _folderMissing = false;

};

} // namespace ChatHelpers
