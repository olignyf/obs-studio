/******************************************************************************
    Copyright (C) 2025 by Dennis Sädtler <saedtler@twitch.tv>

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
******************************************************************************/

#include "OBSBasic.hpp"

#include <docks/OBSDock.hpp>
#include <utility/display-helpers.hpp>

#include <qt-wrappers.hpp>

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QSizePolicy>
#include <QVBoxLayout>

namespace {
constexpr const char *kSecondScreenCanvasName = "Second Screen";
constexpr const char *kShowBothCanvasesId = "__show_both__";
}

void OBSBasic::CanvasRemoved(void *data, calldata_t *params)
{
	OBSCanvas canvas = static_cast<obs_canvas_t *>(calldata_ptr(params, "canvas"));
	QMetaObject::invokeMethod(static_cast<OBSBasic *>(data), &OBSBasic::RemoveCanvas, canvas);
}

const OBS::Canvas &OBSBasic::AddCanvas(const std::string &name, obs_video_info *ovi, int flags)
{
	OBSCanvas canvas = obs_canvas_create(name.c_str(), ovi, flags);
	auto &it = canvases.emplace_back(canvas);
	OnEvent(OBS_FRONTEND_EVENT_CANVAS_ADDED);
	UpdateCanvasSelector();
	return it;
}

bool OBSBasic::RemoveCanvas(OBSCanvas canvas)
{
	bool removed = false;
	if (!canvas) {
		return removed;
	}

	auto canvas_it = std::find(std::begin(canvases), std::end(canvases), canvas);
	if (canvas_it != std::end(canvases)) {
		OBS::Canvas tmp = std::move(*canvas_it);
		canvases.erase(canvas_it);
		removed = true;
	}

	if (removed) {
		OnEvent(OBS_FRONTEND_EVENT_CANVAS_REMOVED);
		UpdateCanvasSelector();
	}

	return removed;
}

void OBSBasic::ClearCanvases()
{
	while (!canvases.empty()) {
		RemoveCanvas(OBSCanvas(canvases.back()));
	}
}

OBSCanvasAutoRelease OBSBasic::GetEditingCanvas()
{
	obs_canvas_t *canvas = obs_weak_canvas_get_canvas(editingCanvas);
	if (canvas)
		return canvas;
	return obs_get_main_canvas();
}

bool OBSBasic::IsEditingMainCanvas()
{
	OBSCanvasAutoRelease editing = GetEditingCanvas();
	OBSCanvasAutoRelease mainCanvas = obs_get_main_canvas();
	return editing.Get() == mainCanvas.Get();
}

bool OBSBasic::SourceBelongsToEditingCanvas(obs_source_t *source)
{
	if (!source)
		return false;

	OBSCanvasAutoRelease editing = GetEditingCanvas();
	OBSCanvasAutoRelease sourceCanvas = obs_source_get_canvas(source);
	return sourceCanvas && editing && sourceCanvas.Get() == editing.Get();
}

static bool canvas_has_any_scene(obs_canvas_t *canvas)
{
	bool found = false;
	obs_canvas_enum_scenes(
		canvas,
		[](void *param, obs_source_t *) {
			*static_cast<bool *>(param) = true;
			return false;
		},
		&found);
	return found;
}

static void ensure_canvas_video(obs_canvas_t *canvas)
{
	obs_video_info ovi;
	if (!canvas || !obs_get_video_info(&ovi))
		return;

	/* Scene-collection load creates extra canvases without a video mix. */
	if (!obs_canvas_has_video(canvas) || !obs_canvas_get_video(canvas)) {
		if (!obs_canvas_reset_video(canvas, &ovi))
			blog(LOG_WARNING, "Failed to reset video for canvas '%s'", obs_canvas_get_name(canvas));
	}
}

obs_canvas_t *OBSBasic::EnsureSecondScreenCanvas()
{
	obs_video_info ovi;
	if (!obs_get_video_info(&ovi)) {
		blog(LOG_WARNING, "Could not create Second Screen canvas: no video info");
		return nullptr;
	}

	for (const auto &canvas : canvases) {
		if (strcmp(obs_canvas_get_name(canvas), kSecondScreenCanvasName) != 0)
			continue;

		ensure_canvas_video(canvas);

		if (!canvas_has_any_scene(canvas)) {
			std::string sceneName = QT_TO_UTF8(QTStr("Basic.Main.DefaultSceneName.Text").arg(2));
			OBSSourceAutoRelease existing = obs_get_source_by_name(sceneName.c_str());
			int n = 3;
			while (existing) {
				existing = nullptr;
				sceneName = QT_TO_UTF8(QTStr("Basic.Main.DefaultSceneName.Text").arg(n++));
				existing = obs_get_source_by_name(sceneName.c_str());
			}

			OBSSceneAutoRelease scene = obs_canvas_scene_create(canvas, sceneName.c_str());
			if (scene)
				obs_canvas_set_channel(canvas, 0, obs_scene_get_source(scene));
		}

		return canvas;
	}

	/* ACTIVATE + SCENE_REF so the mix runs; skip MIX_AUDIO so desktop audio is not doubled. */
	const OBS::Canvas &added = AddCanvas(kSecondScreenCanvasName, &ovi, ACTIVATE | SCENE_REF);
	obs_canvas_t *canvas = added;

	std::string sceneName = QT_TO_UTF8(QTStr("Basic.Main.DefaultSceneName.Text").arg(2));
	OBSSourceAutoRelease existing = obs_get_source_by_name(sceneName.c_str());
	int n = 3;
	while (existing) {
		existing = nullptr;
		sceneName = QT_TO_UTF8(QTStr("Basic.Main.DefaultSceneName.Text").arg(n++));
		existing = obs_get_source_by_name(sceneName.c_str());
	}

	OBSSceneAutoRelease scene = obs_canvas_scene_create(canvas, sceneName.c_str());
	if (scene) {
		obs_canvas_set_channel(canvas, 0, obs_scene_get_source(scene));
		blog(LOG_INFO, "Created Second Screen canvas with scene '%s'", sceneName.c_str());
	}
	return canvas;
}

void OBSBasic::SetEditingCanvas(obs_canvas_t *canvas)
{
	if (!canvas)
		return;

	OBSCanvasAutoRelease current = GetEditingCanvas();
	if (current.Get() == canvas)
		return;

	ensure_canvas_video(canvas);

	OBSSource cur = GetCurrentSceneSource();
	if (cur && current) {
		currentScenePerCanvas[obs_canvas_get_uuid(current)] = OBSGetWeakRef(cur);
	}

	editingCanvas = OBSGetWeakRef(canvas);
	RefreshScenesForEditingCanvas();

	obs_video_info ovi;
	if (obs_canvas_get_video_info(canvas, &ovi)) {
		emit CanvasResized(ovi.base_width, ovi.base_height);
		if (showBothCanvases) {
			OBSCanvasAutoRelease mainCanvas = obs_get_main_canvas();
			obs_video_info mainOvi;
			if (obs_canvas_get_video_info(mainCanvas, &mainOvi))
				ResizePreview(mainOvi.base_width, mainOvi.base_height);
		} else {
			ResizePreview(ovi.base_width, ovi.base_height);
		}
	}

	UpdateCanvasSelector();

	if (showBothCanvases) {
		UpdateShowBothCanvasLabels();
		UpdateShowBothSelectionBorders();
		obs_canvas_t *second = EnsureSecondScreenCanvas();
		obs_video_info secondOvi;
		if (second && obs_canvas_get_video_info(second, &secondOvi))
			ResizeCompanionCanvas(secondOvi.base_width, secondOvi.base_height);
	}
}

void OBSBasic::SyncCanvasScenesToUI()
{
	auto add_missing = [this](obs_source_t *source) {
		if (obs_scene_from_source(source))
			AddScene(source);
		return true;
	};

	for (const auto &canvas : canvases) {
		obs_canvas_enum_scenes(
			canvas,
			[](void *param, obs_source_t *source) {
				return (*static_cast<decltype(add_missing) *>(param))(source);
			},
			&add_missing);
	}
}

void OBSBasic::RefreshScenesForEditingCanvas()
{
	OBSCanvasAutoRelease editing = GetEditingCanvas();
	if (!editing)
		return;

	SyncCanvasScenesToUI();

	auto find_select = [&]() -> QListWidgetItem * {
		OBSWeakSource saved;
		auto it = currentScenePerCanvas.find(obs_canvas_get_uuid(editing));
		if (it != currentScenePerCanvas.end())
			saved = it->second;

		OBSSourceAutoRelease preferred = OBSGetStrongRef(saved);
		QListWidgetItem *select = nullptr;

		for (int i = 0; i < ui->scenes->count(); i++) {
			QListWidgetItem *item = ui->scenes->item(i);
			OBSScene scene = GetOBSRef<OBSScene>(item);
			obs_source_t *source = obs_scene_get_source(scene);
			OBSCanvasAutoRelease sourceCanvas = obs_source_get_canvas(source);
			const bool onCanvas = sourceCanvas && sourceCanvas.Get() == editing.Get();
			item->setHidden(!onCanvas);
			if (!onCanvas)
				continue;

			if (preferred && source == preferred.Get()) {
				select = item;
				break;
			}
			if (!select)
				select = item;
		}
		return select;
	};

	QListWidgetItem *select = find_select();
	if (!select) {
		OBSCanvasAutoRelease mainCanvas = obs_get_main_canvas();
		if (editing.Get() != mainCanvas.Get()) {
			EnsureSecondScreenCanvas();
			SyncCanvasScenesToUI();
			select = find_select();
		}
	}

	ui->scenes->blockSignals(true);
	ui->scenes->setCurrentItem(select);
	ui->scenes->blockSignals(false);

	OBSSource nextSource;
	if (select) {
		OBSScene scene = GetOBSRef<OBSScene>(select);
		nextSource = obs_scene_get_source(scene);
		currentScene = scene.Get();
	} else {
		currentScene = nullptr;
	}

	ApplyEditingCanvasScene(nextSource, true);
	OnEvent(OBS_FRONTEND_EVENT_PREVIEW_SCENE_CHANGED);
	UpdateContextBar();
}

void OBSBasic::ApplyEditingCanvasScene(OBSSource scene, bool force)
{
	OBSCanvasAutoRelease editing = GetEditingCanvas();
	OBSCanvasAutoRelease mainCanvas = obs_get_main_canvas();

	if (!editing)
		return;

	if (editing.Get() == mainCanvas.Get()) {
		if (!IsPreviewProgramMode()) {
			TransitionToScene(scene, force);
		} else if (scene) {
			OBSSource actualLastScene = OBSGetStrongRef(lastScene);
			if (actualLastScene != scene) {
				obs_source_inc_showing(scene);
				if (actualLastScene)
					obs_source_dec_showing(actualLastScene);
				lastScene = OBSGetWeakRef(scene);
			}
		}
		return;
	}

	/* Secondary canvas: drive that canvas's channel 0 for encode + preview. */
	obs_canvas_set_channel(editing, 0, scene);
}

obs_source_t *OBSBasic::CreateSourceOnEditingCanvas(const char *id, const char *name, obs_data_t *settings)
{
	OBSCanvasAutoRelease editing = GetEditingCanvas();
	OBSCanvasAutoRelease mainCanvas = obs_get_main_canvas();
	const char *v_id = obs_get_latest_input_type_id(id);

	if (editing && mainCanvas && editing.Get() != mainCanvas.Get())
		return obs_source_create_canvas(editing, v_id, name, settings, nullptr);

	return obs_source_create(v_id, name, settings, nullptr);
}

void OBSBasic::InitCanvasSwitcher()
{
	if (canvasSelector)
		return;

	canvasSelectorDock = new OBSDock(this);
	canvasSelectorDock->setObjectName(QStringLiteral("canvasSelectorDock"));
	canvasSelectorDock->setWindowTitle(QTStr("Basic.Main.EditingCanvas"));
	canvasSelectorDock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable |
					QDockWidget::DockWidgetFloatable);
	canvasSelectorDock->setAllowedAreas(Qt::AllDockWidgetAreas);

	/* Label is the dock title bar so it is the only drag handle — no extra header. */
	auto *label = new QLabel(QTStr("Basic.Main.EditingCanvas"));
	label->setContentsMargins(8, 4, 8, 4);
	label->setCursor(Qt::OpenHandCursor);
	label->setProperty("class", "label-preview-title");
	canvasSelectorDock->setTitleBarWidget(label);

	auto *content = new QWidget(canvasSelectorDock);
	auto *layout = new QHBoxLayout(content);
	layout->setContentsMargins(8, 2, 8, 6);
	layout->setSpacing(0);
	canvasSelector = new QComboBox(content);
	canvasSelector->setMinimumWidth(160);
	layout->addWidget(canvasSelector, 1);
	canvasSelectorDock->setWidget(content);

	addDockWidget(Qt::TopDockWidgetArea, canvasSelectorDock);

	connect(canvasSelector, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
		&OBSBasic::CanvasSelectorChanged);

	UpdateCanvasSelector();
}

void OBSBasic::UpdateCanvasSelector()
{
	if (!canvasSelector)
		return;

	OBSCanvasAutoRelease editing = GetEditingCanvas();
	const QSignalBlocker blocker(canvasSelector);
	canvasSelector->clear();

	OBSCanvasAutoRelease mainCanvas = obs_get_main_canvas();
	canvasSelector->addItem(QTStr("Basic.Main.MainCanvas"), QString::fromUtf8(obs_canvas_get_uuid(mainCanvas)));

	for (const auto &canvas : canvases) {
		if (obs_canvas_get_flags(canvas) & EPHEMERAL)
			continue;
		canvasSelector->addItem(QString::fromUtf8(obs_canvas_get_name(canvas)),
					QString::fromUtf8(obs_canvas_get_uuid(canvas)));
	}

	canvasSelector->addItem(QTStr("Basic.Main.ShowBothCanvases"), QString::fromUtf8(kShowBothCanvasesId));

	if (showBothCanvases) {
		int idx = canvasSelector->findData(QString::fromUtf8(kShowBothCanvasesId));
		canvasSelector->setCurrentIndex(idx >= 0 ? idx : 0);
		return;
	}

	int idx = canvasSelector->findData(QString::fromUtf8(obs_canvas_get_uuid(editing)));
	if (idx < 0)
		idx = 0;
	canvasSelector->setCurrentIndex(idx);
}

void OBSBasic::CanvasSelectorChanged(int index)
{
	if (index < 0 || !canvasSelector)
		return;

	const QString uuid = canvasSelector->itemData(index).toString();
	if (uuid == QString::fromUtf8(kShowBothCanvasesId)) {
		SetShowBothCanvases(true);
		return;
	}

	SetShowBothCanvases(false);

	OBSCanvasAutoRelease canvas = obs_get_canvas_by_uuid(QT_TO_UTF8(uuid));
	if (!canvas)
		canvas = obs_get_main_canvas();
	SetEditingCanvas(canvas);
}

void OBSBasic::CreateCompanionCanvasDisplay()
{
	if (companionCanvasDisplay)
		return;

	companionCanvasDisplay = new OBSQTDisplay();
	companionCanvasDisplay->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	companionCanvasDisplay->setCursor(Qt::PointingHandCursor);
	companionCanvasDisplay->setToolTip(QTStr("Basic.Main.EditingCanvas"));

	auto displayResize = [this]() {
		obs_canvas_t *second = EnsureSecondScreenCanvas();
		obs_video_info ovi;
		if (second && obs_canvas_get_video_info(second, &ovi))
			ResizeCompanionCanvas(ovi.base_width, ovi.base_height);
	};

	connect(companionCanvasDisplay.data(), &OBSQTDisplay::DisplayResized, this, displayResize);

	auto addDisplay = [this](OBSQTDisplay *window) {
		obs_display_add_draw_callback(window->GetDisplay(), OBSBasic::RenderCompanionCanvas, this);

		obs_canvas_t *second = EnsureSecondScreenCanvas();
		obs_video_info ovi;
		if (second && obs_canvas_get_video_info(second, &ovi))
			ResizeCompanionCanvas(ovi.base_width, ovi.base_height);
	};

	connect(companionCanvasDisplay.data(), &OBSQTDisplay::DisplayCreated, this, addDisplay);

	companionCanvasClickFilter = std::make_unique<OBSEventFilter>([this](QObject *, QEvent *event) {
		if (event->type() == QEvent::MouseButtonPress) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			if (mouse->button() == Qt::LeftButton) {
				CompanionCanvasClicked();
				return true;
			}
		}
		return false;
	});
	companionCanvasDisplay->installEventFilter(companionCanvasClickFilter.get());
}

void OBSBasic::DestroyCompanionCanvasDisplay()
{
	if (companionCanvasClickFilter) {
		if (companionCanvasDisplay)
			companionCanvasDisplay->removeEventFilter(companionCanvasClickFilter.get());
		if (companionCanvasLabel)
			companionCanvasLabel->removeEventFilter(companionCanvasClickFilter.get());
		if (companionCanvasWidget)
			companionCanvasWidget->removeEventFilter(companionCanvasClickFilter.get());
	}
	if (mainCanvasClickFilter) {
		if (ui->previewContainer)
			ui->previewContainer->removeEventFilter(mainCanvasClickFilter.get());
		if (ui->preview)
			ui->preview->removeEventFilter(mainCanvasClickFilter.get());
		if (ui->previewLabel)
			ui->previewLabel->removeEventFilter(mainCanvasClickFilter.get());
	}

	companionCanvasClickFilter.reset();
	mainCanvasClickFilter.reset();

	ui->previewContainer->setStyleSheet(QString());

	delete companionCanvasLabel;
	delete companionCanvasDisplay;
	delete companionCanvasWidget;
	companionCanvasLayout = nullptr;

	if (sizeObserver) {
		sizeObserver->deleteLater();
		sizeObserver = nullptr;
	}
}

void OBSBasic::SetShowBothCanvases(bool enabled)
{
	if (showBothCanvases == enabled)
		return;

	if (enabled && IsPreviewProgramMode())
		SetPreviewProgramMode(false);

	showBothCanvases = enabled;

	if (enabled) {
		if (!previewEnabled)
			EnablePreviewDisplay(true);

		EnsureSecondScreenCanvas();
		CreateCompanionCanvasDisplay();

		companionCanvasLabel = new QLabel(this);
		companionCanvasLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
		companionCanvasLabel->setProperty("class", "label-preview-title");

		companionCanvasWidget = new QWidget();
		companionCanvasWidget->setObjectName(QStringLiteral("companionCanvasWidget"));
		companionCanvasWidget->setCursor(Qt::PointingHandCursor);
		companionCanvasLayout = new QVBoxLayout();
		companionCanvasLayout->setContentsMargins(2, 2, 2, 2);
		companionCanvasLayout->setSpacing(0);
		companionCanvasLayout->addWidget(companionCanvasLabel);
		companionCanvasLayout->addWidget(companionCanvasDisplay);
		companionCanvasWidget->setLayout(companionCanvasLayout);
		companionCanvasWidget->installEventFilter(companionCanvasClickFilter.get());
		companionCanvasLabel->installEventFilter(companionCanvasClickFilter.get());

		mainCanvasClickFilter = std::make_unique<OBSEventFilter>([this](QObject *, QEvent *event) {
			if (!showBothCanvases || IsEditingMainCanvas())
				return false;
			if (event->type() != QEvent::MouseButtonPress)
				return false;
			auto *mouse = static_cast<QMouseEvent *>(event);
			if (mouse->button() != Qt::LeftButton)
				return false;
			MainCanvasPaneClicked();
			return true;
		});
		ui->previewContainer->installEventFilter(mainCanvasClickFilter.get());
		ui->preview->installEventFilter(mainCanvasClickFilter.get());
		ui->previewLabel->installEventFilter(mainCanvasClickFilter.get());

		ui->previewTextLayout->setContentsMargins(2, 2, 2, 2);
		ui->previewLayout->addWidget(companionCanvasWidget);
		sizeObserver = new PreviewProgramSizeObserver(ui->preview, companionCanvasDisplay, this);

		OBSCanvasAutoRelease mainCanvas = obs_get_main_canvas();
		obs_video_info mainOvi;
		if (obs_canvas_get_video_info(mainCanvas, &mainOvi))
			ResizePreview(mainOvi.base_width, mainOvi.base_height);

		obs_canvas_t *second = EnsureSecondScreenCanvas();
		obs_video_info secondOvi;
		if (second && obs_canvas_get_video_info(second, &secondOvi))
			ResizeCompanionCanvas(secondOvi.base_width, secondOvi.base_height);

		UpdateShowBothCanvasLabels();
		UpdateShowBothSelectionBorders();
	} else {
		ui->previewTextLayout->setContentsMargins(0, 0, 0, 0);
		DestroyCompanionCanvasDisplay();
		UpdatePreviewProgramIndicators();
	}

	UpdateCanvasSelector();
}

void OBSBasic::UpdateShowBothCanvasLabels()
{
	if (!showBothCanvases)
		return;

	obs_canvas_t *second = EnsureSecondScreenCanvas();
	const QString secondName =
		second ? QString::fromUtf8(obs_canvas_get_name(second)) : QString::fromUtf8(kSecondScreenCanvasName);

	ui->previewLabel->setVisible(true);
	ui->previewLabel->setText(QTStr("Basic.Main.MainCanvas"));

	if (companionCanvasLabel) {
		companionCanvasLabel->setVisible(true);
		companionCanvasLabel->setText(secondName);
	}
}

void OBSBasic::UpdateShowBothSelectionBorders()
{
	if (!showBothCanvases) {
		ui->previewContainer->setStyleSheet(QString());
		return;
	}

	constexpr const char *selected =
		"border: 2px solid #4A9EFF; border-radius: 2px; background-clip: padding-box;";
	constexpr const char *idle = "border: 2px solid transparent; border-radius: 2px;";

	ui->previewContainer->setStyleSheet(QStringLiteral("QWidget#previewContainer { %1 }")
						    .arg(QLatin1String(IsEditingMainCanvas() ? selected : idle)));

	if (companionCanvasWidget) {
		companionCanvasWidget->setStyleSheet(
			QStringLiteral("QWidget#companionCanvasWidget { %1 }")
				.arg(QLatin1String(IsEditingMainCanvas() ? idle : selected)));
	}
}

void OBSBasic::MainCanvasPaneClicked()
{
	if (!showBothCanvases)
		return;

	OBSCanvasAutoRelease mainCanvas = obs_get_main_canvas();
	SetEditingCanvas(mainCanvas);
}

void OBSBasic::CompanionCanvasClicked()
{
	if (!showBothCanvases)
		return;

	obs_canvas_t *second = EnsureSecondScreenCanvas();
	if (!second)
		return;

	SetEditingCanvas(second);
}

void OBSBasic::ResizeCompanionCanvas(uint32_t cx, uint32_t cy)
{
	if (!companionCanvasDisplay)
		return;

	QSize targetSize = GetPixelSize(companionCanvasDisplay);
	GetScaleAndCenterPos(int(cx), int(cy), targetSize.width() - PREVIEW_EDGE_SIZE * 2,
			     targetSize.height() - PREVIEW_EDGE_SIZE * 2, companionCanvasX, companionCanvasY,
			     companionCanvasScale);

	companionCanvasX += float(PREVIEW_EDGE_SIZE);
	companionCanvasY += float(PREVIEW_EDGE_SIZE);
}

void OBSBasic::RenderCompanionCanvas(void *data, uint32_t, uint32_t)
{
	OBSBasic *window = static_cast<OBSBasic *>(data);
	if (!window->showBothCanvases || !window->companionCanvasDisplay)
		return;

	obs_canvas_t *second = window->EnsureSecondScreenCanvas();
	if (!second)
		return;

	obs_video_info ovi;
	if (!obs_canvas_get_video_info(second, &ovi))
		return;

	GS_DEBUG_MARKER_BEGIN(GS_DEBUG_COLOR_DEFAULT, "RenderCompanionCanvas");

	window->companionCanvasCX = int(window->companionCanvasScale * float(ovi.base_width));
	window->companionCanvasCY = int(window->companionCanvasScale * float(ovi.base_height));

	gs_viewport_push();
	gs_projection_push();

	gs_ortho(0.0f, float(ovi.base_width), 0.0f, float(ovi.base_height), -100.0f, 100.0f);
	gs_set_viewport(window->companionCanvasX, window->companionCanvasY, window->companionCanvasCX,
			window->companionCanvasCY);

	window->DrawBackdrop(float(ovi.base_width), float(ovi.base_height));
	obs_render_canvas_texture_src_color_only(second);
	gs_load_vertexbuffer(nullptr);

	gs_projection_pop();
	gs_viewport_pop();

	GS_DEBUG_MARKER_END();
}
