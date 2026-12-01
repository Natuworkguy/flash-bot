# Models

`face_detection_yunet_2023mar.onnx`: YuNet, a small, fast face detector, from the
[OpenCV Zoo](https://github.com/opencv/opencv_zoo/tree/main/models/face_detection_yunet)
(MIT License). `tools/eyes.py` runs it on this computer, on the pictures the robot streams.

`face_recognition_sface_2021dec.onnx` (not kept here, 38 MB): SFace, from the
[OpenCV Zoo](https://github.com/opencv/opencv_zoo/tree/main/models/face_recognition_sface)
(Apache 2.0). `tools/eyes.py` downloads it the first time someone asks the robot to remember
their face, checks its SHA-256, and keeps it in `~/.flash/bot-faces`.
