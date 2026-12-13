Bitmap fonts for the UI
=======================

ui/font.py looks for these files, in order:

    ChicagoFLF.ttf
    Sysfont.otf
    Sysfont.ttf

If none is present it falls back to pygame's bundled default, which is legible
but not period-correct.

Where to get them
-----------------
ChicagoFLF  Robin Casady's revival of Susan Kare's Chicago, released to the
            public domain. Search "ChicagoFLF" on fontlibrary.org or
            fontsarena.com.

Sysfont     Alina Sava's from-scratch pixel revival of Chicago, SIL Open Font
            License. https://madebyarne.github.io/sysfont

Both are free for commercial use. Apple's original Chicago is not: it shipped
only inside classic Mac OS and has never been separately licensed, so don't
redistribute that one.

Note
----
This is a 1-bit UI. Text is rendered with antialiasing off, so a pixel-drawn
face (Sysfont) looks sharper than a vector one (ChicagoFLF) at small sizes.
Try both at 12 px and 10 px before deciding.
