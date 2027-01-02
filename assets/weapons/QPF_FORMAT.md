# QPF v1
UTF-8 JSON. One file per weapon. Units: metres, Y up, forward is +Z. Rotations are quaternions [x,y,z,w].
Sample frame = time * fps and blend neighbours (lerp translation, slerp rotation). "visible": 0 hides the node that frame.

- weapon: world transform of the gun. It REPLACES the root node transform in the weapon GLB.
- weapon/<Part>: local transform under weapon. It REPLACES the transform of node <Weapon>_<Part>.
- props/<name>: world transform of a temporary mesh given by "mesh" (file#mesh), e.g. the spare magazine or loose rounds.
- events: trigger sounds, muzzle flash, ammo and melee damage from these.
- sections: time ranges for playing fire and reload separately. The fire section holds the whole burst.

Weapons: "Weapons Pack Lowpoly Pro" by 00amza, CC-BY 4.0 (credit required).

Changes to the pack: weapons split into parts, renamed, some magazines added, some melee weapons removed.
Source: https://sketchfab.com/3d-models/weapons-pack-lowpoly-pro-094a428a5dc54bb1a7a06eabae6b7f87 (http://creativecommons.org/licenses/by/4.0/)
