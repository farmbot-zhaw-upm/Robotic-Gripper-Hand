# ssd1306  -  FALTA (libreria externa)

Copia aqui la libreria del OLED que ya usabas (la que da ssd1306.h,
i2c_master_init, ssd1306_display_text_x3, _ssd1306_line...). Por las funciones
parece ser nopnop2002/esp-idf-ssd1306: https://github.com/nopnop2002/esp-idf-ssd1306
(la carpeta que hay que copiar es su components/ssd1306).

CONFIG_SDA_GPIO / CONFIG_SCL_GPIO salen de su Kconfig (o de tu antiguo
main/Kconfig.projbuild). Si estaban en este ultimo, añadelos al menu de main/Kconfig.projbuild.
