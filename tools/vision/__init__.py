"""Flash Bot's eyes on this computer, in parts.

finder: the faces in a picture (YuNet), in its light view and a brightened dark view.
people: who it knows (each person's faces as numbers, never pictures) and its owner.
model: the face recognition model (SFace), fetched once and checked.
recognition: who is who over time, learning someone's face, and its owner known better as time goes.
link: hearing the Flash Bot page, through Flash.

tools/eyes.py puts them together. Nothing here imports OpenCV or NumPy at the top: OpenCV is installed the
first time it is needed, so the parts that don't need it work before then.
"""
