# 3ds_port

The Nintendo 3DS backend. Not started yet.

It will follow Emerald 3DS's split: game translation units (the decompilation
plus bridge files, built with `-DPORT_BRIDGE -DPLATFORM_3DS -DPORTABLE
-DMODERN=1`, seeing only `compat/port_platform.h`) and native translation
units (libctru, Citro2D/Citro3D, NDSP), joined by plain C calls declared in
`include/`.
