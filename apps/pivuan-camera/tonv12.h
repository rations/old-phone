// A GStreamer part for recording: RGBx, as the camera brings it, to NV12 (BT.709), as the encoder wants it. videoconvert can do it
// too, but takes one and a half processors for 30 pictures a second of 1920x1080; this takes a tenth of one.
#pragma once
#include <gst/video/gstvideofilter.h>
#include <gst/video/video.h>

typedef GstVideoFilter ToNv12;
typedef GstVideoFilterClass ToNv12Class;
G_DEFINE_TYPE(ToNv12, to_nv12, GST_TYPE_VIDEO_FILTER)

static void nv12_brightness(const guint8 *__restrict p, guint8 *__restrict y, int w) {
    for (int x = 0; x < w; x++) y[x] = guint8((guint16(p[x * 4] * 47 + p[x * 4 + 1] * 157 + p[x * 4 + 2] * 16 + 128) >> 8) + 16);
}

static void nv12_colour(const guint8 *__restrict p, const guint8 *__restrict q, guint8 *__restrict c, int half) {   // of 2 x 2 pixels
    for (int x = 0; x < half; x++) {
        gint16 r = gint16((p[x * 8] + p[x * 8 + 4] + q[x * 8] + q[x * 8 + 4] + 2) >> 2);
        gint16 g = gint16((p[x * 8 + 1] + p[x * 8 + 5] + q[x * 8 + 1] + q[x * 8 + 5] + 2) >> 2);
        gint16 b = gint16((p[x * 8 + 2] + p[x * 8 + 6] + q[x * 8 + 2] + q[x * 8 + 6] + 2) >> 2);
        c[x * 2] = guint8(((-26 * r - 86 * g + 112 * b + 128) >> 8) + 128);
        c[x * 2 + 1] = guint8(((112 * r - 102 * g - 10 * b + 128) >> 8) + 128);
    }
}

static GstFlowReturn to_nv12_frame(GstVideoFilter *, GstVideoFrame *in, GstVideoFrame *out) {
    const int w = GST_VIDEO_FRAME_WIDTH(in), h = GST_VIDEO_FRAME_HEIGHT(in), from = GST_VIDEO_FRAME_PLANE_STRIDE(in, 0);
    const guint8 *p = static_cast<const guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(in, 0));
    guint8 *y = static_cast<guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(out, 0)), *c = static_cast<guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(out, 1));
    for (int j = 0; j + 1 < h; j += 2, p += from * 2) {
        nv12_brightness(p, y + j * GST_VIDEO_FRAME_PLANE_STRIDE(out, 0), w);
        nv12_brightness(p + from, y + (j + 1) * GST_VIDEO_FRAME_PLANE_STRIDE(out, 0), w);
        nv12_colour(p, p + from, c + j / 2 * GST_VIDEO_FRAME_PLANE_STRIDE(out, 1), w / 2);
    }
    return GST_FLOW_OK;
}

static GstCaps *to_nv12_caps(GstBaseTransform *, GstPadDirection side, GstCaps *caps, GstCaps *filter) {
    GstCaps *other = gst_caps_new_empty();
    for (guint i = 0; i < gst_caps_get_size(caps); i++) {
        GstStructure *s = gst_structure_copy(gst_caps_get_structure(caps, i));
        gst_structure_remove_fields(s, "format", "colorimetry", "chroma-site", nullptr);
        gst_structure_set(s, "format", G_TYPE_STRING, side == GST_PAD_SINK ? "NV12" : "RGBx", nullptr);
        if (side == GST_PAD_SINK) gst_structure_set(s, "colorimetry", G_TYPE_STRING, "bt709", nullptr);
        gst_caps_append_structure(other, s);
    }
    if (filter) {
        GstCaps *both = gst_caps_intersect_full(filter, other, GST_CAPS_INTERSECT_FIRST);
        gst_caps_unref(other);
        other = both;
    }
    return other;
}

static void to_nv12_class_init(ToNv12Class *c) {
    GstElementClass *e = GST_ELEMENT_CLASS(c);
    gst_element_class_set_static_metadata(e, "RGBx to NV12", "Filter/Converter/Video", "The camera's pictures for the encoder", "old-phone");
    GstCaps *in = gst_caps_from_string("video/x-raw,format=RGBx"), *out = gst_caps_from_string("video/x-raw,format=NV12");
    gst_element_class_add_pad_template(e, gst_pad_template_new("sink", GST_PAD_SINK, GST_PAD_ALWAYS, in));
    gst_element_class_add_pad_template(e, gst_pad_template_new("src", GST_PAD_SRC, GST_PAD_ALWAYS, out));
    gst_caps_unref(in), gst_caps_unref(out);
    GST_BASE_TRANSFORM_CLASS(c)->transform_caps = to_nv12_caps;
    GST_VIDEO_FILTER_CLASS(c)->transform_frame = to_nv12_frame;
}

static void to_nv12_init(ToNv12 *) {}
