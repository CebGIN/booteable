# Documentación · índice general

Este directorio separa la documentación compartida de la que pertenece a cada
parte del proyecto.

```text
docs/
  README.md          este índice
  Glosario.md        términos compartidos por la parte 1 y la parte 2
  diagrama.drawio    diagrama del proyecto
  diagramas/         vistas previas del diagrama
  p1/                documentación de la primera parte (tag entrega-p1)
  p2/                documentación de la segunda parte
```

## Documentación compartida

| Documento | Contenido |
|---|---|
| [`Glosario.md`](Glosario.md) | Términos de firmware, particiones, sistemas de archivos, ISO, seguridad y UI |
| [`diagrama.drawio`](diagrama.drawio) | Diagrama editable del proyecto |
| [`diagramas/README.md`](diagramas/README.md) | Vistas previas y regeneración del diagrama |

## Parte 1 · tag `entrega-p1`

| Documento | Contenido |
|---|---|
| [`p1/README.md`](p1/README.md) | Índice de la parte 1 |
| [`p1/Requerimientos.md`](p1/Requerimientos.md) | Requerimientos y pruebas de la parte 1 |
| [`p1/Arquitectura.md`](p1/Arquitectura.md) | Arquitectura, ADRs y formato de la imagen propia |
| [`p1/Plan-de-trabajo.md`](p1/Plan-de-trabajo.md) | WP0–WP5, responsabilidades y criterios |
| [`p1/Evidencias.md`](p1/Evidencias.md) | Evidencias de la corrida de cierre |
| [`p1/Prueba-fisica.md`](p1/Prueba-fisica.md) | Checklist de la prueba física P9 |
| [`p1/Guion-demo.md`](p1/Guion-demo.md) | Guion de la demo de la parte 1 |

## Parte 2 · rama `p2`

| Documento | Contenido |
|---|---|
| [`p2/README.md`](p2/README.md) | Índice de la parte 2 |
| [`p2/Requerimientos.md`](p2/Requerimientos.md) | RF-P2, restricciones, perfiles y pruebas |
| [`p2/Arquitectura.md`](p2/Arquitectura.md) | Módulos, contratos, flujo, FS, particiones y arranque |
| [`p2/Matriz-compatibilidad.md`](p2/Matriz-compatibilidad.md) | Combinaciones válidas y motivos de rechazo |
| [`p2/Perfiles-ISO.md`](p2/Perfiles-ISO.md) | Detección de ISOs Linux |
| [`p2/Syslinux.md`](p2/Syslinux.md) | Arranque BIOS con SYSLINUX embebido |
| [`p2/Plan-de-trabajo.md`](p2/Plan-de-trabajo.md) | WP8–WP16 y criterios de salida |
| [`p2/Pruebas.md`](p2/Pruebas.md) | Suites, fixtures y QEMU |
| [`p2/Prueba-fisica.md`](p2/Prueba-fisica.md) | Checklist de la prueba física P2 |
| [`p2/Evidencias.md`](p2/Evidencias.md) | Registro de la parte 2 |
| [`p2/Guion-demo.md`](p2/Guion-demo.md) | Guion de la demo de la parte 2 |

## Reglas de mantenimiento

- Lo que aplica a ambas partes vive en la raíz de `docs/`.
- Lo específico de una parte vive en `docs/p1/` o `docs/p2/`.
- Los enlaces entre documentos usan rutas relativas.
- La parte 1 está cerrada con el tag `entrega-p1`; sus documentos no se
  reescriben salvo correcciones editoriales.
- La parte 2 se desarrolla en la rama `p2`. La documentación se integra a
  `main` como commit inicial de la parte 2 cuando el equipo lo indique.
