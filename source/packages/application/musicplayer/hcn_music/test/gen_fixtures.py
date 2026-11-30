import os
import struct
import sys

root = sys.argv[1]
JPEG = bytes([0xFF, 0xD8, 0xFF, 0xE0, 0, 16]) + b"JFIF\0" + bytes(9) + bytes([0xFF, 0xD9])
PNG = b"\x89PNG\r\n\x1a\n" + bytes(16)


def frame(fid, payload):
    return fid.encode() + struct.pack(">I", len(payload)) + b"\0\0" + payload


def text(fid, s):
    return frame(fid, b"\0" + s.encode("latin-1"))


def apic(mime, data):
    return frame("APIC", b"\0" + mime.encode() + b"\0" + b"\x03" + b"\0" + data)


def synchsafe(n):
    return bytes([(n >> 21) & 0x7F, (n >> 14) & 0x7F, (n >> 7) & 0x7F, n & 0x7F])


def mp3(path, title, artist, album, track, pic=None):
    frames = text("TIT2", title) + text("TPE1", artist) + text("TALB", album) + text("TRCK", str(track))
    if pic:
        frames += apic(*pic)
    tag = b"ID3" + bytes([3, 0, 0]) + synchsafe(len(frames)) + frames
    audio = (bytes([0xFF, 0xFB, 0x90, 0x00]) + bytes(413)) * 10
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(tag + audio)


mp3(root + "/Rock/ArtistA - AlbumX/01 Song1.mp3", "Song1", "ArtistA", "AlbumX", 1, ("image/jpeg", JPEG))
mp3(root + "/Rock/ArtistA - AlbumX/02 Song2.mp3", "Song2", "ArtistA", "AlbumX", 2)
mp3(root + "/Rock/ArtistB - AlbumY/01 Song3.mp3", "Song3", "ArtistB", "AlbumY", 1, ("image/png", PNG))
mp3(root + "/Jazz/ArtistA - AlbumZ/01 Song4.mp3", "Song4", "ArtistA", "AlbumZ", 1)
mp3(root + "/root_track.mp3", "Rootsong", "ArtistC", "AlbumW", 1)
with open(root + "/Jazz/ArtistA - AlbumZ/01 Song4.lrc", "w") as f:
    f.write("[ti:Song4]\n[00:01.00]first line\n[00:05.50]second line\n[00:10.00]third line\n")
if len(sys.argv) > 2:
    root2 = sys.argv[2]
    mp3(root2 + "/Cue/album.mp3", "CueWhole", "CuePerformer", "CueAlbum", 1)
    with open(root2 + "/Cue/album.cue", "w") as f:
        f.write('PERFORMER "CuePerformer"\nTITLE "CueAlbum"\nFILE "album.mp3" MP3\n')
        for n, tm in ((1, "00:00:00"), (2, "01:30:00"), (3, "03:00:00")):
            f.write('  TRACK %02d AUDIO\n    TITLE "CueT%d"\n    INDEX 01 %s\n' % (n, n, tm))
print("fixtures ok:", sum(len(fs) for _, _, fs in os.walk(root)), "files")
