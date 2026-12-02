#include "svg-utils.hpp"

#include <QSvgRenderer>
#include <QImage>
#include <QPainter>
#include <QByteArray>

// Rasterizes an SVG into a texture: scale_by 1 fits `width`, 2 fits `height`
// (both keeping the aspect ratio), anything else stretches to width x height.
static gs_texture_t *texture_from_renderer(QSvgRenderer &svgRenderer, int width, int height, int scale_by)
{
	if (!svgRenderer.isValid()) {
		return nullptr;
	}
	const int large = 1000000;
	QSize defSize = svgRenderer.defaultSize();

	QSize imageSize;
	if (scale_by == 1) {
		imageSize = defSize.scaled(QSize(width, large), Qt::KeepAspectRatio);
	} else if (scale_by == 2) {
		imageSize = defSize.scaled(QSize(large, height), Qt::KeepAspectRatio);
	} else {
		imageSize = QSize(width, height);
	}

	QImage image(imageSize, QImage::Format_RGBA8888);
	image.fill(Qt::transparent);

	QPainter painter(&image);
	svgRenderer.render(&painter);
	painter.end();

	const uint8_t *ptr = image.constBits();
	obs_enter_graphics();
	gs_texture_t *tex = gs_texture_create(image.width(), image.height(), GS_RGBA, 1, &ptr, 0);
	obs_leave_graphics();
	return tex;
}

gs_texture_t *gs_texture_from_svg_path(const char *path, int width, int height, int scale_by)
{
	QSvgRenderer svgRenderer(QString(path), nullptr);
	return texture_from_renderer(svgRenderer, width, height, scale_by);
}

gs_texture_t *gs_texture_from_svg(const char *svg, int width, int height, int scale_by)
{
	QSvgRenderer svgRenderer(QString(svg).toUtf8());
	return texture_from_renderer(svgRenderer, width, height, scale_by);
}
