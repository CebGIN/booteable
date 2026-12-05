# Preparador de medios USB booteables

## 1. Explicación

El grupo va a construir una aplicación **TUI o GUI** para preparar memorias USB booteables a partir de imágenes de sistemas operativos. El usuario selecciona la imagen, el dispositivo y las opciones de preparación; la aplicación realiza el particionado, formato y transferencia necesarios y comprueba el resultado. Las configuraciones deben aplicarse realmente sobre el dispositivo, no limitarse a controles de interfaz.

## 2. Qué debe hacer

1. **Selección del dispositivo:** listar las unidades disponibles con identificador, capacidad y datos de identificación; seleccionar la USB que se va a preparar.
2. **Selección de imagen:** elegir la imagen del sistema operativo y mostrar su nombre, tamaño e información de compatibilidad que la aplicación pueda determinar.
3. **Modo de preparación:** permitir copiar una imagen completa al dispositivo (escritura en bruto) o preparar el USB extrayendo los archivos de una ISO compatible y configurando su arranque.
4. **Esquema de partición:** seleccionar MBR o GPT en el modo de preparación desde ISO.
5. **Destino de arranque:** seleccionar BIOS o UEFI, de acuerdo con la compatibilidad de la imagen y la configuración.
6. **Sistema de archivos:** seleccionar un sistema de archivos (mínimo 2).
7. **Opciones de formato:** configurar etiqueta del volumen, tamaño de unidad de asignación y formato rápido o completo, según el sistema de archivos y las capacidades disponibles.
8. **Validación de configuración:** actualizar las opciones disponibles cuando cambie la imagen, el dispositivo o el modo; impedir combinaciones incompatibles e indicar el motivo.
9. **Comprobación de capacidad:** verificar que haya espacio suficiente en la USB y que los archivos no superen el tamaño permitido por el sistema de archivos elegido.
10. **Confirmación antes de borrar:** mostrar el dispositivo, la imagen y la configuración final, advertir que se sobrescribirá su contenido y solicitar confirmación explícita.
11. **Preparación real de la USB:** desmontar las unidades necesarias, crear las particiones, aplicar el formato y copiar los datos según el modo seleccionado.
12. **Progreso de la operación:** mostrar etapa actual, avance y resultado, manteniendo la interfaz operativa durante la preparación.
13. **Cancelación:** cancelar antes de iniciar o detener la operación en curso de manera controlada; si el medio queda incompleto, indicarlo.
14. **Sincronización y verificación:** completar las escrituras pendientes y comprobar que los datos quedaron correctamente guardados en la USB antes de indicar que la preparación fue verificada.
15. **Manejo de errores:** mostrar mensajes claros ante falta de permisos, capacidad insuficiente, imagen no admitida, desconexión o fallo de lectura, escritura o verificación.
16. **Arranque comprobable:** el medio preparado debe iniciar el contenido seleccionado en un equipo compatible con la configuración utilizada.

## 3. Reglas de implementación

- **Operaciones reales.** La aplicación debe preparar y verificar la USB usando los servicios del sistema operativo. No debe limitarse a ejecutar otro grabador que haga todo el trabajo.
- **Dos modos distintos.** En escritura en bruto se conserva la estructura de la imagen; las opciones de particionado y formato aparecen deshabilitadas. En preparación desde ISO, las opciones seleccionadas se aplican al medio creado.
- **Arranque funcional.** Formatear y copiar archivos no basta: la aplicación debe preparar también los archivos y las estructuras que necesita el firmware para arrancar.
- **Límites de archivos y firmware.** Se debe considerar el límite de tamaño por archivo y el soporte de arranque del firmware o cargador. MBR/GPT y BIOS/UEFI son configuraciones diferentes, no equivalencias automáticas.
- **Verificación según el modo.** En escritura en bruto se comparan los datos copiados con la imagen original. En preparación desde ISO se comprueban las particiones, el formato y los archivos copiados. También se debe probar que la USB arranque.
- **Destino seguro.** Usar una USB dedicada al laboratorio y respaldar cualquier dato necesario. La aplicación debe volver a comprobar la identidad del destino antes de escribir y rechazar discos del sistema o dispositivos que no pueda identificar de forma segura.
- **Errores y cierre.** Comprobar que todos los datos se escribieron, atender los errores y cerrar los archivos y dispositivos al terminar o cancelar. Una operación incompleta no se presenta como exitosa.
