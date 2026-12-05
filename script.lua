-- Список твоих картинок (файлы должны лежать рядом со скриптом)
local images = {
    "1.png",
    "2.png",
    "3.png",
    "4.png"
}

local currentIndex = 1
local maxImages = #images

-- Функция для безопасной загрузки картинки
local function loadImageSafely(index)
    local filename = images[index]
    -- Проверяем, существует ли файл, чтобы программа не вылетала с ошибкой
    if System.doesFileExist(filename) then
        return Graphics.loadImage(filename)
    else
        return nil
    end
end

local currentImage = loadImageSafely(currentIndex)

while true do
    -- Очищаем экран черным цветом
    Graphics.clear()

    -- Если картинка успешно загрузилась, выводим её на экран (координаты 0, 0)
    if currentImage then
        Graphics.drawImage(0, 0, currentImage)
    else
        -- Если картинка не найдена, можно вывести отладку на экран
        Screen.print(10, 10, "Image not found: " .. images[currentIndex], Color.new(255, 0, 0))
    end

    -- Обновляем буфер экрана
    Screen.flip()

    -- Читаем состояние кнопок геймпада
    local pad = Controls.read()

    -- Нажатие ВПРАВО — следующая картинка
    if Controls.pressed(pad, "right") then
        currentIndex = currentIndex + 1
        if currentIndex > maxImages then
            currentIndex = 1 -- Зацикливаем на начало
        end
        -- Освобождаем память от старой картинки перед загрузкой новой
        if currentImage then
            Graphics.freeImage(currentImage)
        end
        currentImage = loadImageSafely(currentIndex)
    end

    -- Нажатие ВЛЕВО — предыдущая картинка
    if Controls.pressed(pad, "left") then
        currentIndex = currentIndex - 1
        if currentIndex < 1 then
            currentIndex = maxImages -- Зацикливаем на конец
        end
        if currentImage then
            Graphics.freeImage(currentImage)
        end
        currentImage = loadImageSafely(currentIndex)
    end

    -- Нажатие START — выход из программы
    if Controls.pressed(pad, "start") then
        break
    end
end

-- Очищаем память перед выходом
if currentImage then
    Graphics.freeImage(currentImage)
end
