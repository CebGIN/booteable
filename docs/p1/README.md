# Parte 1 · Preparador UEFI con programa de arranque propio

Estado: **cerrada** con el tag anotado `entrega-p1`.

Esta parte construye una USB con un programa de arranque propio
(`BOOTX64.EFI`) dentro de una ESP FAT32 sobre GPT. No carga un sistema operativo
existente.

## Documentos

| Documento | Contenido |
|---|---|
| [`Requerimientos.md`](Requerimientos.md) | Enunciado, RF, RNF y pruebas P1–P10 |
| [`Arquitectura.md`](Arquitectura.md) | Principios, ADRs, componentes, formato GPT/FAT32, seguridad y UI |
| [`Plan-de-trabajo.md`](Plan-de-trabajo.md) | WP0–WP5, responsabilidades y criterios de salida |
| [`Evidencias.md`](Evidencias.md) | Corrida de cierre, build, CTest, imágenes y QEMU |
| [`Prueba-fisica.md`](Prueba-fisica.md) | Checklist de la prueba física P9 |
| [`Guion-demo.md`](Guion-demo.md) | Guion de la demo de la parte 1 |

## Documentación compartida

- [`../Glosario.md`](../Glosario.md): términos de la parte 1 y de la parte 2.
- [`../diagrama.drawio`](../diagrama.drawio): diagrama del proyecto.
- [`../diagramas/README.md`](../diagramas/README.md): vistas previas.

## Continuación

La parte 2 extiende el preparador con imágenes ISO, escritura raw, MBR/GPT,
BIOS/UEFI y FAT16/FAT32. Su documentación está en
[`../p2/README.md`](../p2/README.md).
