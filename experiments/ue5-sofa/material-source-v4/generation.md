# UE5 v4 upholstery generation

Built-in ImageGen tool, 2026-11-11. New images for this UE5 revision. No paid external service API was connected. The outputs are reference-guided approximations, not captured or measured PBR. Roughness and tangent-space relief are inferred in the native material shader, not claimed as scans.

Sources: FLYMEe product 106294. Brown detail: `artifacts/psf-v4-reference/12.jpg`; blue-gray: `apps/ue/Tools/catalog-photos/PSFBlueGray.jpg`. Acquisition URLs and hashes: `artifacts/psf-v4-reference/manifest.json`.

Outputs in this directory: `brown-basecolor-v1.png`, `blue-gray-basecolor-v1.png`. Original generated outputs remain under the user's `.codex/generated_images/01a1b5a8-4b94-74d1-b03b-b8d22e6a8ac6` directory. The project uses its own copies. UE stretches imported source images to a power-of-two texture and creates mipmaps; the originals remain unchanged.

## Brown prompt

Create a brand new UE5 PBR base-color/albedo bitmap for the BROWN vintage leather-look polyester upholstery in reference image 1. The image is ONLY a material reference, not an edit target. Square seamless tile, texture filling edge to edge, 2048px if possible. Represent a 340mm square swatch viewed perfectly straight on. Closely match the reference: warm medium tobacco/caramel brown ground, irregular ultra-fine light tan branching creases, tiny irregular grain, subdued aged color variation. This is leather-look fabric, not cardboard, suede, sponge, or geometric cracked desert. Very fine organic anisotropic crinkle network, NEVER regular Voronoi polygons, white dots, evenly spaced pores, big islands, scratches, seams, stitches, armrests or any objects. Flat evenly illuminated diffuse albedo, no directional light, no specular highlights, no shadows, no vignetting, no perspective, no text. Natural photo microtexture with low contrast at normal viewing distance. New material asset intended for actual 3D rendering, not a rendered sofa picture.

## Blue-gray prompt

Create a brand new UE5 PBR base-color/albedo bitmap for the BLUE-GRAY upholstery in reference image 1. This is ONLY a material reference, not an edit target. Square seamless tile filling edge to edge, ideally 2048px, representing a 340mm square material swatch perfectly straight-on. Match dark slate blue-gray vintage leather-look POLYESTER fabric: subtle organic mottling, very fine irregular creases, tiny woven fibers visible at macro level, soft low-contrast rubbed lighter gray-blue areas. Never geometrical polygon/cell patterns, white dots, repeated marks, seams, stitches, scratches, sofa shapes or other objects. Flat diffuse albedo, perfectly even illumination, no shadows, highlights, gradients, vignette, perspective, borders or text. Photoreal natural surface grain, low contrast enough to look realistic at distance. This is a new independent UE5 texture; do not reuse any prior texture.
