// SPDX-License-Identifier: Apache-2.0
/*
 * Minimal Camera2 NDK still-capture probe for the nikel external provider.
 *
 *   camera2_jpeg [camera-id] [width] [height] [out.jpg]
 *
 * Opens the AIDL camera, creates a JPEG ImageReader, sends one
 * TEMPLATE_STILL_CAPTURE request and saves the first JPEG.
 */
#include <android/binder_process.h>
#include <android/log.h>
#include <camera/NdkCameraCaptureSession.h>
#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <media/NdkImageReader.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TAG "camera2_jpeg"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

static volatile int g_done;
static volatile int g_images;
static const char *g_out;
static int g_yuv;

static void on_disconnected(void *ctx, ACameraDevice *dev)
{
	(void)ctx; (void)dev;
	LOGE("camera disconnected");
	g_done = 1;
}

static void on_error(void *ctx, ACameraDevice *dev, int err)
{
	(void)ctx; (void)dev;
	LOGE("camera error %d", err);
	g_done = 1;
}

static void on_session_closed(void *ctx, ACameraCaptureSession *s)
{
	(void)ctx; (void)s;
}

static void on_session_ready(void *ctx, ACameraCaptureSession *s)
{
	(void)ctx; (void)s;
	LOGI("capture session ready");
}

static void on_session_active(void *ctx, ACameraCaptureSession *s)
{
	(void)ctx; (void)s;
	LOGI("capture session active");
}

static void on_capture_started(void *ctx, ACameraCaptureSession *s,
			       const ACaptureRequest *request, int64_t ts)
{
	(void)ctx; (void)s; (void)request; (void)ts;
	LOGI("capture started");
}

static void on_capture_progressed(void *ctx, ACameraCaptureSession *s,
				  ACaptureRequest *r, const ACameraMetadata *m)
{
	(void)ctx; (void)s; (void)r; (void)m;
}

static void on_capture_completed(void *ctx, ACameraCaptureSession *s,
				 ACaptureRequest *r, const ACameraMetadata *m)
{
	(void)ctx; (void)s; (void)r; (void)m;
	LOGI("capture completed");
}

static void on_capture_failed(void *ctx, ACameraCaptureSession *s,
			      ACaptureRequest *r, ACameraCaptureFailure *f)
{
	(void)ctx; (void)s; (void)r;
	LOGE("capture failed reason=%d", f ? f->reason : -1);
	g_done = 1;
}

static void on_capture_sequence_completed(void *ctx, ACameraCaptureSession *s,
					  int seq, int64_t frame)
{
	(void)ctx; (void)s; (void)seq; (void)frame;
	LOGI("capture sequence completed");
}

static void on_capture_sequence_aborted(void *ctx, ACameraCaptureSession *s,
					int seq)
{
	(void)ctx; (void)s; (void)seq;
	LOGE("capture sequence aborted");
	g_done = 1;
}

static void on_capture_buffer_lost(void *ctx, ACameraCaptureSession *s,
				   ACaptureRequest *r, ANativeWindow *w, int64_t ts)
{
	(void)ctx; (void)s; (void)r; (void)w; (void)ts;
	LOGE("capture buffer lost");
}

static void on_image(void *ctx, AImageReader *reader)
{
	(void)ctx;
	AImage *image = NULL;
	media_status_t st = AImageReader_acquireNextImage(reader, &image);
	int32_t len = 0;
	uint8_t *data = NULL;
	FILE *fp;

	if (st != AMEDIA_OK || !image) {
		LOGE("acquire image: %d", st);
		return;
	}
	if (g_yuv) {
		int32_t planes = 0;
		AImage_getNumberOfPlanes(image, &planes);
		st = AImage_getPlaneData(image, 0, &data, &len);
		LOGI("yuv planes=%d ylen=%d", planes, len);
	} else {
		st = AImage_getPlaneData(image, 0, &data, &len);
	}
	if (st != AMEDIA_OK || !data || len <= 0) {
		LOGE("get plane 0: %d len=%d", st, len);
		AImage_delete(image);
		return;
	}
	fp = fopen(g_out, "wb");
	if (fp) {
		fwrite(data, 1, len, fp);
		fclose(fp);
		LOGI("wrote %s (%d bytes)", g_out, len);
		g_images++;
	} else {
		LOGE("open %s failed", g_out);
	}
	AImage_delete(image);
	g_done = 1;
}

int main(int argc, char **argv)
{
	const char *id = argc > 1 ? argv[1] : "0";
	int w = argc > 2 ? atoi(argv[2]) : 640;
	int h = argc > 3 ? atoi(argv[3]) : 480;
	ACameraManager *mgr;
	ACameraIdList *ids = NULL;
	ACameraDevice *dev = NULL;
	AImageReader *reader = NULL;
	ANativeWindow *window = NULL;
	ACaptureSessionOutputContainer *outputs = NULL;
	ACaptureSessionOutput *out = NULL;
	ACameraCaptureSession *session = NULL;
	ACaptureRequest *req = NULL;
	ACameraOutputTarget *target = NULL;
	ACameraDevice_StateCallbacks dev_cb = {
		.onDisconnected = on_disconnected,
		.onError = on_error,
	};
	ACameraCaptureSession_stateCallbacks sess_cb = {
		.onClosed = on_session_closed,
		.onReady = on_session_ready,
		.onActive = on_session_active,
	};
	ACameraCaptureSession_captureCallbacks cap_cb = {
		.onCaptureStarted = on_capture_started,
		.onCaptureProgressed = on_capture_progressed,
		.onCaptureCompleted = on_capture_completed,
		.onCaptureFailed = on_capture_failed,
		.onCaptureSequenceCompleted = on_capture_sequence_completed,
		.onCaptureSequenceAborted = on_capture_sequence_aborted,
		.onCaptureBufferLost = on_capture_buffer_lost,
	};
	AImageReader_ImageListener img_cb = { .onImageAvailable = on_image };
	int i, seq = 0;

	g_out = argc > 4 ? argv[4] : "/data/local/tmp/camera2.jpg";
	g_yuv = argc > 5 && !strcmp(argv[5], "yuv");

	/*
	 * AImageReader creates its BufferQueue in this process, so cameraserver's
	 * RequestThread calls dequeueBuffer() over binder into us.  A native
	 * client starts with no binder threads; without this the dequeueBuffer
	 * transaction never completes, the request never reaches the camera HAL
	 * and the session hangs ("Can't dequeue next output buffer: Broken pipe"
	 * once this process exits).
	 */
	ABinderProcess_setThreadPoolMaxThreadCount(4);
	ABinderProcess_startThreadPool();

	mgr = ACameraManager_create();
	if (!mgr) {
		LOGE("ACameraManager_create failed");
		return 1;
	}
	if (ACameraManager_getCameraIdList(mgr, &ids) != AMEDIA_OK) {
		LOGE("getCameraIdList failed");
		return 1;
	}
	LOGI("cameras: %d", ids->numCameras);
	for (i = 0; i < ids->numCameras; i++)
		LOGI("  id=%s", ids->cameraIds[i]);

	{
		camera_status_t ost = ACameraManager_openCamera(mgr, id, &dev_cb,
							       &dev);

		if (ost != AMEDIA_OK) {
			LOGE("openCamera %s failed: %d", id, ost);
			return 1;
		}
	}
	LOGI("opened camera %s", id);

	if (AImageReader_new(w, h, g_yuv ? AIMAGE_FORMAT_YUV_420_888 : AIMAGE_FORMAT_JPEG,
			     2, &reader) != AMEDIA_OK) {
		LOGE("AImageReader_new failed");
		return 1;
	}
	LOGI("image reader created %dx%d %s", w, h, g_yuv ? "YUV420" : "JPEG");
	AImageReader_setImageListener(reader, &img_cb);
	if (AImageReader_getWindow(reader, &window) != AMEDIA_OK) {
		LOGE("getWindow failed");
		return 1;
	}
	LOGI("image reader window ready");
	ACaptureSessionOutput_create(window, &out);
	ACaptureSessionOutputContainer_create(&outputs);
	ACaptureSessionOutputContainer_add(outputs, out);

	if (ACameraDevice_createCaptureRequest(dev, TEMPLATE_STILL_CAPTURE,
					       &req) != AMEDIA_OK) {
		LOGE("createCaptureRequest failed");
		return 1;
	}
	ACameraOutputTarget_create(window, &target);
	ACaptureRequest_addTarget(req, target);

	LOGI("creating capture session");
	{
		camera_status_t cst = ACameraDevice_createCaptureSession(dev, outputs,
									&sess_cb, &session);

		if (cst != AMEDIA_OK) {
			LOGE("createCaptureSession failed: %d", cst);
			return 1;
		}
	}
	LOGI("capture session created");

	if (ACameraCaptureSession_capture(session, &cap_cb, 1, &req, &seq) !=
	    AMEDIA_OK) {
		LOGE("capture failed");
		return 1;
	}
	LOGI("capture queued seq=%d", seq);

	for (i = 0; i < 150 && !g_done; i++)
		usleep(100000);
	LOGI("done: images=%d", g_images);

	ACameraCaptureSession_close(session);
	ACameraDevice_close(dev);
	if (target)
		ACameraOutputTarget_free(target);
	if (req)
		ACaptureRequest_free(req);
	if (out)
		ACaptureSessionOutput_free(out);
	if (outputs)
		ACaptureSessionOutputContainer_free(outputs);
	if (reader)
		AImageReader_delete(reader);
	ACameraManager_deleteCameraIdList(ids);
	ACameraManager_delete(mgr);

	return g_images > 0 ? 0 : 1;
}
